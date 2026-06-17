/**
 * @file pipeline.cpp
 * @brief 多路流水线编排 - 实现
 *
 * 架构：
 *   source[0] ──┐
 *   source[1] ──┤──→ queueA → Infer → output_queues[0] → StreamSink[0] → RTSP
 *   source[N] ──┘    ↑                    ├─ output_queues[1] → StreamSink[1] → RTSP
 *                stream_id               └─ output_queues[N] → StreamSink[N] → RTSP
 */
#include "pipeline.h"

#include <iostream>
#include <chrono>

// ======================== 公开接口 ========================

Pipeline::Pipeline(std::vector<StreamConfig> configs)
    : configs_(std::move(configs)) {}

Pipeline::~Pipeline() {
    Stop();
}

bool Pipeline::Init() {
    if (configs_.empty()) {
        std::cerr << "[Pipeline] 没有配置任何视频流" << std::endl;
        return false;
    }

    // 1. 初始化昇腾运行时
    if (!ascend_.valid()) {
        std::cerr << "[Pipeline] AscendContext 初始化失败" << std::endl;
        return false;
    }

    // 2. 加载模型（所有流共享一个模型实例）
    if (!model_.Load(config::MODEL_PATH)) {
        return false;
    }

    // 3. 初始化所有采集源
    output_queues_.resize(configs_.size());
    //从config队列中读取流配置
    for (auto& cfg : configs_) {
        auto source = std::make_unique<CaptureSource>(
            cfg.stream_id, cfg.input_url,
            cfg.width, cfg.height, cfg.fps);
        if (!source->Open()) {
            std::cerr << "[Pipeline] 采集源 " << cfg.input_url << " 打开失败" << std::endl;
            return false;
        }
        sources_.push_back(std::move(source));
    }

    // 4. 初始化所有编码推流端
    sinks_.reserve(configs_.size());
    for (auto& cfg : configs_) {
        auto sink = std::make_unique<StreamSink>(cfg);
        if (!sink->Init()) {
            std::cerr << "[Pipeline] 推流端 " << cfg.output_url << " 初始化失败" << std::endl;
            // 不阻断，允许无输出运行
        }
        sinks_.push_back(std::move(sink));
    }

    std::cout << "\n========== 流水线就绪！" << configs_.size() << " 路 NPU 推理 ==========\n";
    for (auto& cfg : configs_) {
        std::cout << "  [" << cfg.stream_id << "] "
                  << cfg.input_url << "  →  " << cfg.output_url << std::endl;
    }
    std::cout << "========================================================\n" << std::endl;
    return true;
}

void Pipeline::Run() {
    if (!running_ || configs_.empty()) return;

    // 1. 启动所有采集线程
    capture_threads_.reserve(sources_.size());
    for (size_t i = 0; i < sources_.size(); ++i) {
        capture_threads_.emplace_back(&Pipeline::CaptureLoop, this, i);
    }

    // 2. 启动推理线程
    infer_thread_ = std::thread(&Pipeline::InferenceLoop, this);

    // 3. 启动所有推流线程
    for (auto& sink : sinks_) {
        sink->Start();
    }

    // 主线程阻塞等待退出信号
    while (running_) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }

    // ===== 安全停止 =====

    // 先停采集（不再生产新帧）
    queue_a_.shutdown();
    for (auto& t : capture_threads_) {
        if (t.joinable()) t.join();
    }

    // 停推理（处理完队列中剩下的帧）
    for (auto& q : output_queues_) {
        q.shutdown();
    }
    if (infer_thread_.joinable()) infer_thread_.join();

    // 停推流
    for (auto& sink : sinks_) {
        sink->Stop();
    }

    // 释放资源
    for (auto& src : sources_) {
        src->Close();
    }
    sources_.clear();
    model_.Unload();

    std::cout << "[Pipeline] 流水线安全退出" << std::endl;
}

void Pipeline::Stop() {
    running_ = false;
}

// ======================== 采集线程 ========================

void Pipeline::CaptureLoop(int sourceIndex) {
    auto& source = *sources_[sourceIndex];// ① 拿到第 N 路采集源
    int sid = source.stream_id();

    std::cout << "[Pipeline] 采集线程 [" << sid << "] 启动" << std::endl;

    while (running_) {
        FrameData fd = source.Read();
        if (fd.frame.empty()) continue;

        fd.stream_id = sid;  // 确保 stream_id 正确
        queue_a_.push(fd);
    }

    std::cout << "[Pipeline] 采集线程 [" << sid << "] 退出" << std::endl;
}

// ======================== 推理线程 ========================

void Pipeline::InferenceLoop() {
    ascend_.SetCurrent();

    std::cout << "[Pipeline] 推理线程启动（共享模型处理 "
              << configs_.size() << " 路流）" << std::endl;

    // 预分配 letterbox 画布
    cv::Mat letterboxFrame(config::MODEL_INPUT_SIZE, config::MODEL_INPUT_SIZE,
                           CV_8UC3, cv::Scalar(0, 0, 0));

    int inferFrames = 0;
    auto lastLogTime = std::chrono::steady_clock::now();

    while (running_) {
        FrameData fd = queue_a_.pop();
        if (fd.frame.empty()) continue;

        auto now = std::chrono::steady_clock::now();

        // 每 5 秒日志
        if (std::chrono::duration_cast<std::chrono::seconds>(now - lastLogTime).count() >= 5) {
            double fps = inferFrames / 5.0;
            std::cout << "[Infer] 总 FPS=" << fps
                      << " QA=" << queue_a_.size()
                      << " stream=" << fd.stream_id << std::endl;
            inferFrames = 0;
            lastLogTime = now;
        }

        fd.inferStartTime = std::chrono::steady_clock::now();

        // 采集→推理延迟（排队等待时间）
        double capToInferMs = std::chrono::duration<double, std::milli>(
            fd.inferStartTime - fd.captureTime).count();

        // ===== Letterbox resize =====
        float scale = std::min(static_cast<float>(config::MODEL_INPUT_SIZE) / fd.frame.cols,
                               static_cast<float>(config::MODEL_INPUT_SIZE) / fd.frame.rows);
        int new_w = static_cast<int>(fd.frame.cols * scale);
        int new_h = static_cast<int>(fd.frame.rows * scale);
        int pad_x = (config::MODEL_INPUT_SIZE - new_w) / 2;
        int pad_y = (config::MODEL_INPUT_SIZE - new_h) / 2;

        cv::Mat scaledFrame;
        cv::resize(fd.frame, scaledFrame, cv::Size(new_w, new_h), 0, 0, cv::INTER_LINEAR);
        scaledFrame.copyTo(letterboxFrame(cv::Rect(pad_x, pad_y, new_w, new_h)));

        fd.scale = scale;
        fd.pad_x = pad_x;
        fd.pad_y = pad_y;

        std::vector<uint8_t> inputImage(
            letterboxFrame.data,
            letterboxFrame.data + letterboxFrame.step * config::MODEL_INPUT_SIZE);

        // NPU 推理 + 后处理
        fd.detections.clear();
        model_.Execute(inputImage,
                       config::MODEL_INPUT_SIZE, config::MODEL_INPUT_SIZE,
                       fd.detections,
                       fd.original_cols, fd.original_rows,
                       fd.scale, fd.pad_x, fd.pad_y);

        fd.inferEndTime = std::chrono::steady_clock::now();
        double inferMs = std::chrono::duration<double, std::milli>(
            fd.inferEndTime - fd.inferStartTime).count();

        if ((inferFrames % 30) == 0) {
            std::cout << "[Latency] stream=" << fd.stream_id
                      << "  cap→infer=" << static_cast<int>(capToInferMs)
                      << "ms  infer=" << static_cast<int>(inferMs) << "ms" << std::endl;
        }

        // 按 stream_id 分发到对应输出队列
        int sid = fd.stream_id;
        if (sid >= 0 && sid < static_cast<int>(output_queues_.size())) {
            output_queues_[sid].push(fd);
        }

        inferFrames++;
    }

    std::cout << "[Pipeline] 推理线程退出" << std::endl;
}
