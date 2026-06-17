/**
 * @file streamer.cpp
 * @brief RTSP 推流模块 - 实现
 */
#include "streamer.h"

Streamer::Streamer() {
    start_time_ = std::chrono::steady_clock::now();
}

Streamer::~Streamer() {
    Disconnect();
}

bool Streamer::Connect(const std::string& rtspUrl) {
    // 解析 RTSP URL: rtsp://host:port/streamname
    std::string s = rtspUrl.substr(7);  // 去掉 "rtsp://"
    size_t colonPos = s.find(':');
    size_t slashPos = s.find('/');

    if (colonPos == std::string::npos || slashPos == std::string::npos) {
        std::cerr << "[Streamer] RTSP URL 格式错误: " << rtspUrl << std::endl;
        return false;
    }

    host_ = s.substr(0, colonPos);
    port_ = std::stoi(s.substr(colonPos + 1, slashPos - colonPos - 1));
    stream_name_ = s.substr(slashPos + 1);
    if (stream_name_.empty()) stream_name_ = "live";

    std::cout << "[Streamer] 目标: " << host_ << ":" << port_ << "/" << stream_name_ << std::endl;

    // 1. 创建 socket 连接
    sockfd_ = connectToTarget(host_.c_str(), port_);
    if (sockfd_ < 0) {
        std::cerr << "[Streamer] 连接失败" << std::endl;
        return false;
    }

    // 2. 分配 RTP 包
    rtp_packet_ = (struct RtpPacket*)malloc(500000);
    if (!rtp_packet_) {
        std::cerr << "[Streamer] RTP 包分配失败" << std::endl;
        close(sockfd_);
        sockfd_ = -1;
        return false;
    }
    rtpHeaderInit(rtp_packet_, 0, 0, 0, RTP_VESION, RTP_PAYLOAD_TYPE_H264, 0,
                  0, 0, timestamp_base_);

    // 3. RTSP 握手（无 SPS/PPS，通过带内传输）
    char sessionId[128] = {0};
    std::vector<uint8_t> emptySps, emptyPps;
    if (rtspPushHandshake(sockfd_, host_.c_str(), port_, stream_name_.c_str(),
                          sessionId, sizeof(sessionId),
                          emptySps, emptyPps, true, false) < 0) {
        std::cerr << "[Streamer] RTSP 握手失败" << std::endl;
        free(rtp_packet_);
        rtp_packet_ = nullptr;
        close(sockfd_);
        sockfd_ = -1;
        return false;
    }

    std::cout << "[Streamer] RTSP 握手成功，开始推流" << std::endl;
    return true;
}

void Streamer::Disconnect() {
    if (rtp_packet_) {
        free(rtp_packet_);
        rtp_packet_ = nullptr;
    }
    if (sockfd_ >= 0) {
        close(sockfd_);
        sockfd_ = -1;
    }
}

bool Streamer::SendFrame(const uint8_t* data, size_t size, uint32_t pts) {
    if (sockfd_ < 0 || !rtp_packet_) return false;

    rtp_packet_->rtpHeader.timestamp = timestamp_base_ + pts;

    int ret = rtpSendH264Frame(sockfd_, sock_mutex_, rtp_packet_,
                                const_cast<char*>(reinterpret_cast<const char*>(data)),
                                static_cast<uint32_t>(size));
    return ret > 0;
}

uint32_t Streamer::PushPts() {
    auto curTime = std::chrono::steady_clock::now();
    double elapsedSecs = std::chrono::duration<double>(curTime - start_time_).count();
    uint32_t pts = static_cast<uint32_t>(elapsedSecs * 90000.0);
    pts_queue_.push({pts, curTime});
    return pts;
}

uint32_t Streamer::PopPts(double& encodeMs) {
    if (pts_queue_.empty()) {
        encodeMs = 0;
        return 0;
    }

    auto entry = pts_queue_.front();
    pts_queue_.pop();
    encodeMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - entry.second).count();
    return entry.first;
}
