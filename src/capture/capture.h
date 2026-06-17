#pragma once
/**
 * @file capture.h
 * @brief 摄像头采集模块
 *
 * 封装 OpenCV V4L2 摄像头初始化、曝光控制、帧读取。
 */

#include <opencv2/opencv.hpp>
#include <atomic>
#include <chrono>
#include <iostream>
#include <string>

#include "common/types.h"
#include "config/config.h"

class Capture {
public:
    Capture() = default;
    ~Capture();

    // 禁止拷贝
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;

    /**
     * @brief 打开摄像头
     * @param cameraId 摄像头设备 ID
     * @param width    目标宽度
     * @param height   目标高度
     * @param fps      目标帧率
     * @return true 成功
     */
    bool Open(int cameraId, int width, int height, int fps);

    /** @brief 关闭摄像头 */
    void Close();

    /** @brief 读取一帧（阻塞）*/
    FrameData Read();

    bool is_open() const { return cap_.isOpened(); }

    /** @brief 测量到的实际采集帧率 */
    double measuredFps() const { return fps_; }

private:
    int  camera_id_ = 0;
    cv::VideoCapture cap_;

    // 统计
    double fps_ = 0.0;
    int    frame_count_ = 0;
    std::chrono::steady_clock::time_point last_read_time_;
    std::chrono::steady_clock::time_point last_log_time_;

    void ApplyCameraControls();
    void LogStats();
};
