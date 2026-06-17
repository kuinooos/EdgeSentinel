#pragma once
/**
 * @file pipeline.h
 * @brief 多路流水线编排（N路采集 → 推理 → N路编码推流）
 *
 * 支持同时采集多路视频源（摄像头/RTSP/文件），
 * 统一经 NPU 推理后，每路独立编码推流到 RTSP。
 *
 * 线程模型：
 *   N × CaptureLoop(读帧→queueA)
 *       1 × InferenceLoop(queueA→per-stream queues)
 *           N × StreamSink(画框→编码→推流)
 */

#include <thread>
#include <atomic>
#include <vector>
#include <memory>
#include <csignal>
#include <iostream>

#include "common/safe_queue.h"
#include "common/types.h"
#include "runtime/ascend_context.h"
#include "inference/model.h"
#include "capture/source.h"
#include "pipeline/stream_sink.h"

class Pipeline {
public:
    /**
     * @param configs  多路流配置列表
     */
    explicit Pipeline(std::vector<StreamConfig> configs);
    ~Pipeline();

    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    /** @brief 初始化所有组件（昇腾运行时 + 模型 + 采集 + 编码器 + RTSP） */
    bool Init();

    /** @brief 启动流水线（阻塞，直到 Stop 被调用） */
    void Run();

    /** @brief 请求安全停止 */
    void Stop();

    /** @brief 流数量 */
    size_t stream_count() const { return configs_.size(); }

private:
    std::vector<StreamConfig> configs_;

    // ---- 核心组件 ----
    AscendContext ascend_;
    Model         model_;

    // ---- 采集（每路一个 CaptureSource + 独立线程） ----
    std::vector<std::unique_ptr<CaptureSource>> sources_;
    std::vector<std::thread> capture_threads_;

    // ---- 共享输入队列（Capture → Inference） ----
    SafeQueue<FrameData> queue_a_{static_cast<size_t>(16)};

    // ---- 推理（单线程，按 stream_id 分发） ----
    std::thread infer_thread_;

    // ---- 输出队列（每路一个，Inference → StreamSink） ----
    std::vector<SafeQueue<FrameData>> output_queues_;

    // ---- 编码推流（每路一个 StreamSink，独立线程） ----
    std::vector<std::unique_ptr<StreamSink>> sinks_;

    // ---- 控制 ----
    std::atomic<bool> running_{true};

    // ---- 线程函数 ----
    /** @brief 采集线程：从指定 source 读帧推入 queueA */
    void CaptureLoop(int sourceIndex);

    /** @brief 推理线程：从 queueA 取帧 → letterbox → NPU 推理 → 分发 */
    void InferenceLoop();
};
