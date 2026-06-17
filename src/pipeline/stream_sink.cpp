/**
 * @file stream_sink.cpp
 * @brief 单路编码推流 - 实现
 *
 * StreamSink 从 input_queue 获取已推理的帧，
 * 画检测框 → FFmpeg 硬编码 → RTP 推流。
 *
 * 与编码器的交互使用 poll() 多路复用 pipe FD：
 *
 *   queue → draw → stdin[1] ──→ FFmpeg ──→ stdout[0] ──→ H264 buf ──→ Streamer → RTP
 *                       ↑                        ↑
 *                   poll(POLLOUT)            poll(POLLIN)
 */
#include "stream_sink.h"

StreamSink::StreamSink(const StreamConfig& config)
    : config_(config) {}

StreamSink::~StreamSink() {
    Stop();
}

bool StreamSink::Init() {
    // 1. 启动编码器
    if (!encoder_.Start()) {
        std::cerr << "[Sink:" << config_.stream_id << "] 编码器启动失败" << std::endl;
        return false;
    }

    // 2. 连接 RTSP
    if (!streamer_.Connect(config_.output_url)) {
        std::cerr << "[Sink:" << config_.stream_id << "] RTSP 连接失败" << std::endl;
        // 不阻断，编码器继续运行
    }

    return true;
}

void StreamSink::Start() {
    if (running_) return;
    running_ = true;
    thread_ = std::thread(&StreamSink::StreamLoop, this);
}

void StreamSink::Stop() {
    running_ = false;
    input_queue_.shutdown();
    if (thread_.joinable())
        thread_.join();
    encoder_.Stop();
    streamer_.Disconnect();
    std::cout << "[Sink:" << config_.stream_id << "] 已停止" << std::endl;
}

// ======================== H.264 工具函数 ========================

bool StreamSink::IsStartCode(const uint8_t* buf, size_t len, int& startLen) {
    if (len >= 4 && buf[0] == 0 && buf[1] == 0 && buf[2] == 0 && buf[3] == 1) {
        startLen = 4;
        return true;
    }
    if (len >= 3 && buf[0] == 0 && buf[1] == 0 && buf[2] == 1) {
        startLen = 3;
        return true;
    }
    return false;
}

size_t StreamSink::FindFrameBoundary(const uint8_t* buf, size_t len, size_t searchStart) {
    for (size_t i = searchStart; i + 3 < len;) {
        int scLen = 0;
        if (!IsStartCode(buf + i, len - i, scLen)) {
            i++;
            continue;
        }
        int nalHeaderPos = i + scLen;
        if (nalHeaderPos < static_cast<int>(len)) {
            uint8_t nalType = buf[nalHeaderPos] & 0x1F;
            if (nalType == 1 || nalType == 5)
                return i;
        }
        i += scLen;
    }
    return len;
}

void StreamSink::DrawDetections(cv::Mat& frame, const std::vector<Detection>& detections) {
    for (const auto& det : detections) {
        cv::rectangle(frame, det.box, cv::Scalar(0, 255, 0), 2);
        std::string label = config::COCO_CLASSES[det.classId] + ": " +
                            cv::format("%.2f", det.confidence);
        cv::putText(frame, label,
                    cv::Point(det.box.x, std::max(15, det.box.y - 5)),
                    cv::FONT_HERSHEY_SIMPLEX, 0.5,
                    cv::Scalar(0, 255, 0), 2);
    }
}

// ======================== 编码推流主循环 ========================

void StreamSink::StreamLoop() {
    std::cout << "[Sink:" << config_.stream_id << "] 线程启动 → "
              << config_.output_url << std::endl;

    const size_t BGR_FRAME_SIZE = static_cast<size_t>(config_.width) *
                                  static_cast<size_t>(config_.height) * 3;

    // H.264 累积缓冲区
    std::vector<uint8_t> h264Buf(config::H264_BUF_SIZE);
    uint32_t h264BufLen = 0;

    FrameData fd;
    const uint8_t* writePtr = nullptr;
    size_t writeRemain = 0;
    bool needNewFrame = true;

    double drawMs = 0;
    auto lastLogTime = std::chrono::steady_clock::now();
    int framesSent = 0;

    while (running_) {
        auto now = std::chrono::steady_clock::now();

        // 每 5 秒日志 + 检查 ffmpeg 存活
        if (std::chrono::duration_cast<std::chrono::seconds>(now - lastLogTime).count() >= 5) {
            if (!encoder_.IsAlive()) {
                std::cerr << "[Sink:" << config_.stream_id << "] ffmpeg 已退出!" << std::endl;
                break;
            }
            double fps = framesSent / 5.0;
            std::cout << "[Sink:" << config_.stream_id << "] FPS=" << fps
                      << "  h264Buf=" << h264BufLen << std::endl;
            framesSent = 0;
            lastLogTime = now;
        }

        // 取新帧 + 画框
        if (needNewFrame) {
            FrameData tempFd = input_queue_.tryPop(10);
            if (tempFd.original_cols == 0) {
                // poll 继续检查 pipe，不阻塞
            } else {
                fd = std::move(tempFd);

                // 端到端延迟
                fd.popTime = std::chrono::steady_clock::now();
                double totalLatMs = std::chrono::duration<double, std::milli>(
                    fd.popTime - fd.captureTime).count();

                // 画框
                auto drawStart = std::chrono::steady_clock::now();
                DrawDetections(fd.frame, fd.detections);
                auto drawEnd = std::chrono::steady_clock::now();
                drawMs = std::chrono::duration<double, std::milli>(drawEnd - drawStart).count();

                static int latCount = 0;
                if ((latCount++ % 30) == 0) {
                    std::cout << "[Sink:" << config_.stream_id << "] totalLat="
                              << static_cast<int>(totalLatMs) << "ms"
                              << "  draw=" << static_cast<int>(drawMs) << "ms" << std::endl;
                }

                writePtr = fd.frame.ptr<uint8_t>(0);
                writeRemain = BGR_FRAME_SIZE;
                needNewFrame = false;
            }
        }

        // poll() 多路复用：stdin 可写 + stdout 可读
        struct pollfd pfds[2];
        pfds[0].fd     = encoder_.stdin_fd();
        pfds[0].events = (writeRemain > 0) ? POLLOUT : 0;
        pfds[1].fd     = encoder_.stdout_fd();
        pfds[1].events = POLLIN;

        int pollRet = poll(pfds, 2, 10);
        if (pollRet < 0) {
            if (errno == EINTR) continue;
            std::cerr << "[Sink:" << config_.stream_id << "] poll error: "
                      << strerror(errno) << std::endl;
            break;
        }

        // stdout 可读 → 读 H.264
        if (pfds[1].revents & POLLIN) {
            while (h264BufLen + 65536 <= static_cast<uint32_t>(config::H264_BUF_SIZE)) {
                size_t n = encoder_.ReadH264(h264Buf.data() + h264BufLen, 65536);
                if (n > 0) {
                    h264BufLen += static_cast<uint32_t>(n);
                } else {
                    break;
                }
            }
        }
        if (pfds[1].revents & (POLLERR | POLLHUP)) {
            std::cerr << "[Sink:" << config_.stream_id << "] ffmpeg stdout closed" << std::endl;
            break;
        }

        // stdin 可写 → 写 BGR
        if (pfds[0].revents & POLLOUT && writeRemain > 0) {
            size_t n = encoder_.WriteBGR(writePtr, writeRemain);
            if (n > 0) {
                writePtr += n;
                writeRemain -= n;
                if (writeRemain == 0) {
                    needNewFrame = true;
                    streamer_.PushPts();
                }
            }
        }
        if (pfds[0].revents & (POLLERR | POLLHUP)) {
            std::cerr << "[Sink:" << config_.stream_id << "] ffmpeg stdin closed" << std::endl;
            break;
        }

        // 从累积缓冲区提取完整 H.264 帧并发送
        while (h264BufLen > 0) {
            int startLen = 0;
            if (!IsStartCode(h264Buf.data(), h264BufLen, startLen)) {
                static int dropCnt = 0;
                if (++dropCnt <= 3)
                    std::cerr << "[Sink:" << config_.stream_id << "] 丢弃残余 ("
                              << h264BufLen << " B)" << std::endl;
                h264BufLen = 0;
                break;
            }

            size_t frameEnd = FindFrameBoundary(h264Buf.data(), h264BufLen,
                                                 static_cast<size_t>(startLen));
            if (frameEnd >= h264BufLen) break;

            double encodeMs = 0;
            uint32_t pts = streamer_.PopPts(encodeMs);

            auto rtpStart = std::chrono::steady_clock::now();
            streamer_.SendFrame(h264Buf.data(), frameEnd, pts);
            auto rtpEnd = std::chrono::steady_clock::now();
            double rtpSendMs = std::chrono::duration<double, std::milli>(rtpEnd - rtpStart).count();

            static int latCount = 0;
            if ((latCount++ % 60) == 0) {
                std::cout << "[Sink:" << config_.stream_id << "] encode="
                          << static_cast<int>(encodeMs) << "ms"
                          << "  rtpsend=" << static_cast<int>(rtpSendMs) << "ms" << std::endl;
            }

            framesSent++;

            uint32_t remain = h264BufLen - static_cast<uint32_t>(frameEnd);
            if (remain > 0)
                memmove(h264Buf.data(), h264Buf.data() + frameEnd, remain);
            h264BufLen = remain;
        }
    }

    std::cout << "[Sink:" << config_.stream_id << "] 线程退出" << std::endl;
}
