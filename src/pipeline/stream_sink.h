#pragma once
/**
 * @file stream_sink.h
 * @brief 单路编码推流封装
 *
 * 封装了一路完整输出流水线：
 *   queue → 画框 → Encoder(FFmpeg) → H264解析 → Streamer(RTP推流)
 *
 * Pipeline 中每路流对应一个 StreamSink 实例，各自独立线程运行。
 */

#include <thread>
#include <atomic>
#include <chrono>
#include <iostream>
#include <vector>
#include <cstring>
#include <cstdint>
#include <poll.h>
#include <unistd.h>
#include <queue>

#include "common/safe_queue.h"
#include "common/types.h"
#include "config/config.h"
#include "encoder/encoder.h"
#include "encoder/streamer.h"

class StreamSink {
public:
    /**
     * @param config  流配置（包含 output_url, stream_id, 分辨率等）
     */
    explicit StreamSink(const StreamConfig& config);
    ~StreamSink();

    // 禁止拷贝
    StreamSink(const StreamSink&) = delete;
    StreamSink& operator=(const StreamSink&) = delete;

    /** @brief 初始化编码器 + RTSP 连接 */
    bool Init();

    /** @brief 启动内部线程 */
    void Start();

    /** @brief 停止内部线程，释放资源 */
    void Stop();

    /** @brief 输入队列（InferenceLoop 推帧到这里） */
    SafeQueue<FrameData>& input_queue() { return input_queue_; }

    int stream_id() const { return config_.stream_id; }
    bool running() const { return running_; }

private:
    StreamConfig config_;

    SafeQueue<FrameData> input_queue_{4};

    Encoder  encoder_;
    Streamer streamer_;

    std::thread thread_;
    std::atomic<bool> running_{false};

    /** @brief 线程主循环：poll 编码器 pipe + 画框 + 推流 */
    void StreamLoop();

    /** @brief H.264 起始码检测 */
    static bool IsStartCode(const uint8_t* buf, size_t len, int& startLen);

    /** @brief 查找 H.264 帧边界 */
    static size_t FindFrameBoundary(const uint8_t* buf, size_t len, size_t searchStart);

    /** @brief 在帧上画检测框 */
    void DrawDetections(cv::Mat& frame, const std::vector<Detection>& detections);
};
