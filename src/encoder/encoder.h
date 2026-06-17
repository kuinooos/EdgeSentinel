#pragma once
/**
 * @file encoder.h
 * @brief FFmpeg 硬件编码子进程管理
 *
 * 通过 fork + exec 启动 FFmpeg（h264_ascend 硬编），
 * 通过 pipe 向其写入 BGR 帧、读取编码后的 H.264 数据。
 *
 * 使用方式：
 *   1. Start()  → 创建子进程
 *   2. stdin_fd() / stdout_fd()  → 获取 pipe 文件描述符用于 poll()
 *   3. WriteBGR() / ReadH264()  → 帧级读写
 *   4. Stop()   → 终止子进程
 */

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <cerrno>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <signal.h>
#include <fcntl.h>
#include <poll.h>

class Encoder {
public:
    /**
     * @param width  输入图像宽度
     * @param height 输入图像高度
     * @param fps    目标帧率
     */
    Encoder(int width, int height, int fps);
    ~Encoder();

    // 禁止拷贝
    Encoder(const Encoder&) = delete;
    Encoder& operator=(const Encoder&) = delete;

    /** @brief 启动 FFmpeg 子进程 */
    bool Start();

    /** @brief 停止 FFmpeg 子进程 */
    void Stop();

    /** @brief 获取 BGR 写入 pipe 的 FD（用于 poll() 的 POLLOUT） */
    int stdin_fd() const { return stdin_pipe_[1]; }

    /** @brief 获取 H.264 读取 pipe 的 FD（用于 poll() 的 POLLIN） */
    int stdout_fd() const { return stdout_pipe_[0]; }

    /** @brief 非阻塞写入 BGR 数据 */
    size_t WriteBGR(const uint8_t* data, size_t size);

    /** @brief 非阻塞读取编码后的 H.264 数据 */
    size_t ReadH264(uint8_t* buf, size_t buf_size);

    /** @brief 子进程是否存活 */
    bool IsAlive() const;

    int width()  const { return width_; }
    int height() const { return height_; }
    int fps()    const { return fps_; }

private:
    int width_;
    int height_;
    int fps_;

    pid_t pid_ = -1;
    int stdin_pipe_[2]  = {-1, -1};  // [0]=read(ffmpeg), [1]=write(us)
    int stdout_pipe_[2] = {-1, -1};  // [0]=read(us),  [1]=write(ffmpeg)

    bool ForkAndExec();
    void SetNonBlocking(int fd);
};
