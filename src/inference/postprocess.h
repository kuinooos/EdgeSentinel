#pragma once
/**
 * @file postprocess.h
 * @brief YOLOv8 推理结果后处理（纯计算，无状态）
 *
 * 包含 NMS（非极大值抑制）和 YOLOv8 输出解析。
 * 纯函数式设计，便于独立测试。
 */

#include <vector>
#include <opencv2/opencv.hpp>

#include "common/types.h"
#include "config/config.h"

/**
 * @brief 非极大值抑制（NMS）
 * @param boxes        候选框列表
 * @param confidences  对应置信度
 * @param confThreshold 置信度阈值
 * @param nmsThreshold  IoU 阈值
 * @param indices      输出参数，保留框的索引
 */
void nmsBoxes(const std::vector<cv::Rect>& boxes,
              const std::vector<float>& confidences,
              float confThreshold,
              float nmsThreshold,
              std::vector<int>& indices);

/**
 * @brief YOLOv8 推理结果后处理
 *
 * 使用 Cache-Friendly 行优先扫描算法解析模型输出，
 * 经 NMS 筛选后得到最终检测结果。
 *
 * @param output      模型输出的 float 数组指针 (shape: [84, 8400])
 * @param org_w       原始图像宽度
 * @param org_h       原始图像高度
 * @param scale       letterbox 缩放比例
 * @param pad_x       letterbox 水平填充
 * @param pad_y       letterbox 垂直填充
 * @param detections  输出参数，检测结果列表
 */
void postprocess(const float* __restrict__ output,
                 int org_w, int org_h,
                 float scale, int pad_x, int pad_y,
                 std::vector<Detection>& detections);
