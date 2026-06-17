#pragma once
/**
 * @file source.h
 * @brief 统一视频采集源（摄像头 / RTSP / 本地文件）
 *
 * 使用 OpenCV VideoCapture 统一处理所有输入类型：
 *   - camera://0 或 0       → USB/V4L2 摄像头
 *   - rtsp://...             → RTSP 网络流
 *   - file://video.mp4       → 本地视频文件
 *   - /dev/video0            → 设备路径
 *
 * OpenCV 的 VideoCapture::open(string) 原生支持以上所有格式。
 * 本地摄像头额外做 V4L2 曝光/增益控制。
 */

#include <string>
#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>
#include <cstdlib>   // std::system

#include <opencv2/opencv.hpp>

#include "common/types.h"
#include "config/config.h"

class CaptureSource {
public:
    /**
     * @param streamId  流标识（0, 1, 2...）
     * @param url       输入源 URL
     * @param width     目标宽度
     * @param height    目标高度
     * @param fps       目标帧率
     */
    CaptureSource(int streamId, std::string url,
                  int width = config::WIDTH,
                  int height = config::HEIGHT,
                  int fps = config::TARGET_FPS);
    ~CaptureSource();

    // 禁止拷贝
    CaptureSource(const CaptureSource&) = delete;
    CaptureSource& operator=(const CaptureSource&) = delete;

    /** @brief 打开输入源 */
    bool Open();

    /** @brief 关闭输入源 */
    void Close();

    /**
     * @brief 读取一帧（阻塞）
     * @return FrameData，frame.empty() 表示读取失败
     */
    FrameData Read();

    /** @brief 是否已打开 */
    bool is_open() const { return cap_.isOpened(); }

    int stream_id() const { return stream_id_; }
    const std::string& url() const { return url_; }

    /** @brief 人类可读的源描述 */
    std::string label() const;

    /** @brief 测量到的实际帧率 */
    double fps() const { return fps_; }

    /** @brief 输入源类型 */
    enum class Type { CAMERA, RTSP, FILE, UNKNOWN };
    Type type() const { return type_; }

private:
    int         stream_id_;
    std::string url_;
    int         target_width_;
    int         target_height_;
    int         target_fps_;
    Type        type_ = UNKNOWN;

    cv::VideoCapture cap_;

    // 统计
    double fps_ = 0.0;
    int    frame_count_ = 0;
    std::chrono::steady_clock::time_point last_read_time_;
    std::chrono::steady_clock::time_point last_log_time_;

    Type DetectType(const std::string& url);
    void ApplyV4L2Controls();
    void LogStats();
};
