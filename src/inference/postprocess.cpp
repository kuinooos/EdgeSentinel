/**
 * @file postprocess.cpp
 * @brief YOLOv8 推理后处理实现
 *
 * 核心思路：
 * - 行优先扫描 80 行置信度分数（Cache-Friendly，L1 Miss 率从 100% 降到 ~6%）
 * - 类别偏移法一次 NMS 搞定所有类别（Batched NMS）
 */
#include "postprocess.h"

#include <numeric>   // std::iota
#include <algorithm> // std::sort

// ======================== NMS 实现 ========================

/*
NMS（非极大值抑制）是如何工作的？
我们可以用一个简单的例子来理解它的运行步骤。假设画面中只有一只猫，但因为位置重叠，有 3 个预测点都框出了这只猫，分别产生了 A、B、C 三个框：
  框 A：置信度 0.90
  框 B：置信度 0.85
  框 C：置信度 0.70

NMS 处理这些重叠框的逻辑如下：
第一步：按置信度排序
  将所有候选框按照置信度（得分）从高到低进行排序。
  在我们的例子中，顺序是：A (0.90) -> B (0.85) -> C (0.70)。
第二步：选出最优框，并计算重叠度
  首先拿走得分最高的 框 A (0.90)，将其放入"确定保留"的名单中。
  用 框 A 去和剩下所有的框（B 和 C）逐一计算 IoU（Intersection over Union，交并比）。
  什么是 IoU？简单来说就是两个框的"重合面积 / 总面积"。数值在 0 到 1 之间，重合度越高，IoU 越接近 1。
第三步：抑制（删除）重合度过高的框
  在 nmsBoxes 中，设定的 IoU 阈值是 0.45（即 45% 的重叠度）。
  计算 框 A 与 框 B 的 IoU。因为它们框的是同一只猫，重合度非常高，算出来 IoU 可能是 0.80。
  因为 0.80 > 0.45（超过了阈值），说明 框 B 和 框 A 预测的是同一个东西。既然 A 已经最准了，框 B 就会被直接删掉（抑制）。
  计算 框 A 与 框 C 的 IoU。算出来 IoU 可能是 0.65。
  同样 0.65 > 0.45，框 C 也会被删掉。
第四步：循环往复
  继续在剩下的候选框里找下一个得分最高的，重复上述过程，直到所有候选框都被处理完毕（要么被保留，要么被删除）。
*/

void nmsBoxes(const std::vector<cv::Rect>& boxes,
              const std::vector<float>& confidences,
              float confThreshold,
              float nmsThreshold,
              std::vector<int>& indices)
{
    std::vector<int> order(boxes.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int i, int j) {
        return confidences[i] > confidences[j];
    });

    std::vector<bool> suppressed(boxes.size(), false);
    for (size_t i = 0; i < order.size(); ++i) {
        if (suppressed[order[i]]) continue;
        indices.push_back(order[i]);
        const cv::Rect& boxA = boxes[order[i]];
        float areaA = static_cast<float>(boxA.area());
        for (size_t j = i + 1; j < order.size(); ++j) {
            if (suppressed[order[j]]) continue;
            const cv::Rect& boxB = boxes[order[j]];
            float inter = static_cast<float>((boxA & boxB).area());
            if (inter / (areaA + static_cast<float>(boxB.area()) - inter) > nmsThreshold) {
                suppressed[order[j]] = true;
            }
        }
    }
}

// ======================== YOLOv8 后处理 ========================

void postprocess(const float* __restrict__ output,
                 int org_w, int org_h,
                 float scale, int pad_x, int pad_y,
                 std::vector<Detection>& detections)
{
    using namespace config;

    std::vector<cv::Rect> boxes;
    std::vector<float>    confidences;
    std::vector<int>      classIds;

    // 坐标缩放因子
    float scale_x = static_cast<float>(org_w) / (MODEL_INPUT_SIZE * scale);
    float scale_y = static_cast<float>(org_h) / (MODEL_INPUT_SIZE * scale);

    // ===== Cache-Friendly 优化: 完全行优先遍历 =====
    //
    // 原始 output 布局: [84, 8400] 行优先连续存储
    //   row 0-3:  bbox  (x_center, y_center, w, h)
    //   row 4-83: class scores (80 classes)
    //
    // 传统写法（外层 col，内层 row）每访问一个 score 都要纵向跳转 33KB：
    //   score = output[(row+4)*8400 + col]   // 每次 row+1 → 地址 +8400
    //   8400*80 = 672,000 次纵向大跳转 → 几乎每次都是 L1 Cache Miss
    //
    // 优化策略:
    //   1. 先分配 max_scores/target_class_ids 两个数组（8400个）。
    //   2. 外层 row（4→83），内层 col（0→8399）—— 完全行优先顺序读取。
    //      每个 score 的地址是连续的：row_ptr[col] = output[row*8400 + col]
    //      CPU 硬件预取器可以完美工作，L1 Cache Miss 趋近于零。
    //   3. 对每个通过阈值的 anchor，直接从 output 读取 bbox（仅 4 次纵向读取，
    //      且只有少数 anchor 通过阈值，代价可忽略）。
    //
    // 当 col = 0 时，发生一次 Cache Miss，CPU 从内存中载入 col = 0 所在的 64 字节 Cache Line。
    // 因为一个 Cache Line 可以容纳 16 个 float，所以接下来的 col = 1 到 col = 15 的访问全部直接命中缓存（Cache Hit）。
    // 直到 col = 16 时，才会再次发生一次 Cache Miss，载入下一个 Cache Line。
    // 通过这种"完全行优先"的修改，Cache Miss 的概率从原来的 100% 降到了约 6%（1/16）

    // Step 1: 行优先扫描 80 行置信度，找每个 anchor 的最高分和对应类别
    std::vector<float> max_scores(NUM_ANCHORS, 0.0f);
    std::vector<int>   target_class_ids(NUM_ANCHORS, -1);

    for (int row = 4; row < 4 + NUM_CLASSES; ++row) {
        const float* __restrict__ row_ptr = output + (size_t)row * NUM_ANCHORS;
        for (int col = 0; col < NUM_ANCHORS; ++col) {
            float score = row_ptr[col];       // ← 顺序读取，100% 缓存命中
            if (score > max_scores[col]) {
                max_scores[col] = score;
                target_class_ids[col] = row - 4;
            }
        }
    }

    // Step 2: 遍历 anchor，筛选超过阈值的并读取 bbox
    for (int col = 0; col < NUM_ANCHORS; ++col) {
        float max_score = max_scores[col];
        if (max_score > CONF_THRESH) {
            int class_id = target_class_ids[col];

            float x_center = output[col];
            float y_center = output[1 * NUM_ANCHORS + col];
            float w        = output[2 * NUM_ANCHORS + col];
            float h        = output[3 * NUM_ANCHORS + col];

            float orig_x = (x_center - pad_x) * scale_x;
            float orig_y = (y_center - pad_y) * scale_y;
            float orig_w = w * scale_x;
            float orig_h = h * scale_y;

            boxes.push_back(cv::Rect(
                static_cast<int>(orig_x - orig_w / 2.0f),
                static_cast<int>(orig_y - orig_h / 2.0f),
                static_cast<int>(orig_w),
                static_cast<int>(orig_h)));
            confidences.push_back(max_score);
            classIds.push_back(class_id);
        }
    }

    // ===== 类别偏移法（Batched NMS） =====
    //
    // 原理：将不同类别的框在空间上强行拉开。每个框的坐标加上 "classId * 100000" 偏移量，
    // 使得不同类别的框相隔数万像素 → IoU 强制为 0 → 绝不会互相抑制。
    // 同类别的框偏移量相同，依然可以正常计算 IoU 并进行 NMS。
    //
    // 这是 torchvision.ops.batched_nms 在底层采用的数学技巧，
    // 比"逐类别循环调用 NMS"性能更高（一次 NMS 搞定所有类别，无循环开销）。
    std::vector<cv::Rect> offset_boxes;
    offset_boxes.reserve(boxes.size());
    for (size_t i = 0; i < boxes.size(); ++i) {
        float offset = static_cast<float>(classIds[i]) * 100000.0f;
        offset_boxes.push_back(cv::Rect(
            static_cast<int>(static_cast<float>(boxes[i].x) + offset),
            static_cast<int>(static_cast<float>(boxes[i].y) + offset),
            boxes[i].width,
            boxes[i].height
        ));
    }

    std::vector<int> indices;
    nmsBoxes(offset_boxes, confidences, CONF_THRESH, NMS_THRESH, indices);

    detections.clear();
    detections.reserve(indices.size());
    for (int idx : indices) {
        Detection det;
        det.box        = boxes[idx];
        det.confidence = confidences[idx];
        det.classId    = classIds[idx];
        detections.push_back(det);
    }
}
