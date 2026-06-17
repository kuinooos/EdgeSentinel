#pragma once
/**
 * @file streamer.h
 * @brief RTSP 推流模块
 *
 * 封装 RTSP 推流握手、RTP 打包发送。
 * 底层复用 client.cpp/h 提供的 connectToTarget / rtspPushHandshake / rtpSendH264Frame。
 */

#include <string>
#include <vector>
#include <cstdint>
#include <mutex>
#include <queue>
#include <chrono>
#include <iostream>
#include <cstdlib>  // malloc/free

#include "client.h"
#include "rtp.h"

class Streamer {
public:
    Streamer();
    ~Streamer();

    // 禁止拷贝
    Streamer(const Streamer&) = delete;
    Streamer& operator=(const Streamer&) = delete;

    /**
     * @brief 连接并完成 RTSP 推流握手
     * @param rtspUrl 格式: rtsp://ip:port/streamname
     * @return true 成功
     */
    bool Connect(const std::string& rtspUrl);

    /** @brief 断开连接 */
    void Disconnect();

    /**
     * @brief 发送一帧完整 H.264 数据（含起始码）
     * @param data      H.264 帧数据（含 start code）
     * @param size      数据大小
     * @param pts       时间戳（90kHz 时钟）
     * @return true 发送成功
     */
    bool SendFrame(const uint8_t* data, size_t size, uint32_t pts);

    /** @brief socket 文件描述符 */
    int socket_fd() const { return sockfd_; }

    /** @brief 是否已连接 */
    bool connected() const { return sockfd_ >= 0; }

    /**
     * @brief 注册 BGR 帧写入完成事件，产生对应的 PTS
     * @return PTS 值（90kHz 基准）
     */
    uint32_t PushPts();

    /**
     * @brief 获取下一个待发送帧的 PTS
     * @param[out] encodeMs 编码耗时（ms）
     * @return PTS 值，0 表示队列为空
     */
    uint32_t PopPts(double& encodeMs);

private:
    int      sockfd_ = -1;
    int      port_   = 0;
    std::string host_;
    std::string stream_name_;

    RtpPacket* rtp_packet_ = nullptr;
    std::mutex sock_mutex_;
    uint32_t   timestamp_base_ = 0x88923423;

    // PTS 队列：保证 BGR 帧与 H.264 帧严格 1:1 对应
    std::queue<std::pair<uint32_t, std::chrono::steady_clock::time_point>> pts_queue_;
    std::chrono::steady_clock::time_point start_time_;
};
