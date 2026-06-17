#pragma once
/**
 * @file types.h
 * @brief 跨模块共享的数据结构
 *
 * 所有流水线阶段共用的类型，独立无依赖。
 */

#include <opencv2/opencv.hpp>
#include <vector>
#include <chrono>
#include <string>

/**
 * @brief 单个检测结果
 */
struct Detection {
    cv::Rect box;
    float    confidence = 0.0f;
    int      classId    = -1;
};

/**
 * @brief 流水线中的帧数据结构
 *
 * 携带采集时间戳、推理耗时、检测结果等元数据，
 * 随帧在流水线中传递，用于延迟分析。
 */
struct FrameData {
    cv::Mat  frame;
    int      original_cols = 0;
    int      original_rows = 0;
    float    scale  = 1.0f;
    int      pad_x  = 0;
    int      pad_y  = 0;
    int      stream_id = 0;         // 来源流标识（多路支持）

    std::vector<Detection> detections;

    // ---- 延迟打点时间戳 ----
    std::chrono::steady_clock::time_point captureTime;      // 采集完成
    std::chrono::steady_clock::time_point inferStartTime;   // 推理开始
    std::chrono::steady_clock::time_point inferEndTime;     // 推理完成
    std::chrono::steady_clock::time_point popTime;          // 推流线程取帧
};

/**
 * @brief 流配置：描述一路输入→输出映射
 */
struct StreamConfig {
    std::string input_url;      // camera://0, rtsp://..., /dev/video0, file.mp4
    std::string output_url;     // rtsp://ip:port/stream
    int         stream_id = 0;
    int         width  = 640;
    int         height = 480;
    int         fps    = 30;
};
