#pragma once
/**
 * @file config.h
 * @brief 全局配置常量集中管理
 *
 * 所有可调参数汇集于此，不再散落在各个源文件中。
 * 使用 C++17 inline 变量，支持 header-only 零开销。
 */

#include <string>
#include <vector>

namespace config {

// ======================== 视频参数 ========================
inline constexpr int WIDTH           = 640;
inline constexpr int HEIGHT          = 480;
inline constexpr int TARGET_FPS      = 30;
inline constexpr int CAMERA_ID       = 0;  // 默认摄像头 ID

// ======================== 模型参数 ========================
inline const std::string MODEL_PATH       = "yolov8n.om";
inline constexpr int      MODEL_INPUT_SIZE = 640;

// ======================== YOLOv8 后处理参数 ========================
inline constexpr float CONF_THRESH    = 0.25f;
inline constexpr float NMS_THRESH     = 0.45f;
inline constexpr int   NUM_ANCHORS    = 8400;
inline constexpr int   NUM_CLASSES    = 80;

// ======================== 流水线队列缓冲 ========================
inline constexpr int QUEUE_A_SIZE = 8;   // 采集 → 推理
inline constexpr int QUEUE_B_SIZE = 8;   // 推理 → 编码推流

// ======================== 编码参数 ========================
inline constexpr int H264_BUF_SIZE = 2 * 1024 * 1024;  // H.264 累积缓冲区 2MB

// ======================== DVPP 硬件对齐宏 ========================
#ifndef ALIGN_UP
#define ALIGN_UP(x, a)  (((x) + ((a) - 1)) & ~((a) - 1))
#endif

// ======================== COCO 类别名 ========================
inline const std::vector<std::string> COCO_CLASSES = {
    "person", "bicycle", "car", "motorcycle", "airplane", "bus", "train", "truck", "boat", "traffic light",
    "fire hydrant", "stop sign", "parking meter", "bench", "bird", "cat", "dog", "horse", "sheep", "cow",
    "elephant", "bear", "zebra", "giraffe", "backpack", "umbrella", "handbag", "tie", "suitcase", "frisbee",
    "skis", "snowboard", "sports ball", "kite", "baseball bat", "baseball glove", "skateboard", "surfboard",
    "tennis racket", "bottle", "wine glass", "cup", "fork", "knife", "spoon", "bowl", "banana", "apple",
    "sandwich", "orange", "broccoli", "carrot", "hot dog", "pizza", "donut", "cake", "chair", "couch",
    "potted plant", "bed", "dining table", "toilet", "tv", "laptop", "mouse", "remote", "keyboard", "cell phone",
    "microwave", "oven", "toaster", "sink", "refrigerator", "book", "clock", "vase", "scissors", "teddy bear",
    "hair drier", "toothbrush"
};

}  // namespace config
