/**
 * @file encoder.cpp
 * @brief FFmpeg 硬件编码子进程管理 - 实现
 */
#include "encoder.h"

Encoder::Encoder(int width, int height, int fps)
    : width_(width), height_(height), fps_(fps) {}

Encoder::~Encoder() {
    Stop();
}

bool Encoder::Start() {
    if (pid_ > 0) {
        std::cerr << "[Encoder] 已在运行" << std::endl;
        return true;
    }

    // 创建管道
    if (pipe(stdin_pipe_) != 0) {
        std::cerr << "[Encoder] stdin pipe 创建失败: " << strerror(errno) << std::endl;
        return false;
    }
    if (pipe(stdout_pipe_) != 0) {
        std::cerr << "[Encoder] stdout pipe 创建失败: " << strerror(errno) << std::endl;
        close(stdin_pipe_[0]);  close(stdin_pipe_[1]);
        stdin_pipe_[0] = stdin_pipe_[1] = -1;
        return false;
    }

    if (!ForkAndExec()) {
        close(stdin_pipe_[0]);  close(stdin_pipe_[1]);
        close(stdout_pipe_[0]); close(stdout_pipe_[1]);
        stdin_pipe_[0] = stdin_pipe_[1] = -1;
        stdout_pipe_[0] = stdout_pipe_[1] = -1;
        return false;
    }

    // 父进程：关闭不需要的端
    close(stdin_pipe_[0]);   stdin_pipe_[0] = -1;   // 关闭读端
    close(stdout_pipe_[1]);  stdout_pipe_[1] = -1;  // 关闭写端

    // 设置 1MB 管道缓冲
    if (fcntl(stdout_pipe_[0], F_SETPIPE_SZ, 1024 * 1024) < 0)
        std::cerr << "[Encoder] 提示: stdout 管道缓冲设置失败(" << strerror(errno) << ")" << std::endl;
    if (fcntl(stdin_pipe_[1], F_SETPIPE_SZ, 1024 * 1024) < 0)
        std::cerr << "[Encoder] 提示: stdin 管道缓冲设置失败(" << strerror(errno) << ")" << std::endl;

    // 设置非阻塞 I/O
    SetNonBlocking(stdin_pipe_[1]);
    SetNonBlocking(stdout_pipe_[0]);

    std::cout << "[Encoder] FFmpeg 子进程启动 (pid=" << pid_ << ")" << std::endl;
    return true;
}

void Encoder::Stop() {
    // 关闭 stdin 通知 ffmpeg 结束
    if (stdin_pipe_[1] >= 0) {
        close(stdin_pipe_[1]);
        stdin_pipe_[1] = -1;
    }

    // 等待子进程退出
    if (pid_ > 0) {
        int status;
        for (int i = 0; i < 10; i++) {
            if (waitpid(pid_, &status, WNOHANG) == pid_) {
                pid_ = -1;
                break;
            }
            usleep(100000);  // 100ms
        }
        if (pid_ > 0) {
            kill(pid_, SIGTERM);
            waitpid(pid_, &status, 0);
            pid_ = -1;
        }
        std::cout << "[Encoder] FFmpeg 子进程已终止" << std::endl;
    }

    // 关闭剩余的管道端
    if (stdout_pipe_[0] >= 0) {
        close(stdout_pipe_[0]);
        stdout_pipe_[0] = -1;
    }

    // 确保所有管道端都已关闭
    if (stdin_pipe_[0] >= 0)  { close(stdin_pipe_[0]);  stdin_pipe_[0] = -1; }
    if (stdin_pipe_[1] >= 0)  { close(stdin_pipe_[1]);  stdin_pipe_[1] = -1; }
    if (stdout_pipe_[1] >= 0) { close(stdout_pipe_[1]); stdout_pipe_[1] = -1; }
}

size_t Encoder::WriteBGR(const uint8_t* data, size_t size) {
    ssize_t n = write(stdin_pipe_[1], data, size);
    if (n < 0) {
        if (errno != EAGAIN) {
            std::cerr << "[Encoder] 写入 ffmpeg stdin 失败: " << strerror(errno) << std::endl;
        }
        return 0;
    }
    return static_cast<size_t>(n);
}

size_t Encoder::ReadH264(uint8_t* buf, size_t buf_size) {
    ssize_t n = read(stdout_pipe_[0], buf, buf_size);
    if (n < 0) {
        if (errno != EAGAIN) {
            std::cerr << "[Encoder] 读取 ffmpeg stdout 失败: " << strerror(errno) << std::endl;
        }
        return 0;
    }
    return static_cast<size_t>(n);
}

bool Encoder::IsAlive() const {
    if (pid_ <= 0) return false;
    int status;
    return waitpid(pid_, &status, WNOHANG) != pid_;
}

bool Encoder::ForkAndExec() {
    pid_ = fork();
    if (pid_ < 0) {
        std::cerr << "[Encoder] fork 失败: " << strerror(errno) << std::endl;
        return false;
    }

    if (pid_ == 0) {
        // ---- 子进程 ----
        dup2(stdin_pipe_[0], STDIN_FILENO);
        dup2(stdout_pipe_[1], STDOUT_FILENO);

        // 关闭所有 pipe 端
        close(stdin_pipe_[0]);  close(stdin_pipe_[1]);
        close(stdout_pipe_[0]); close(stdout_pipe_[1]);

        // stderr → /dev/null
        int devNull = open("/dev/null", O_WRONLY);
        if (devNull >= 0) {
            dup2(devNull, STDERR_FILENO);
            close(devNull);
        }

        // 使用 h264_ascend 硬编码
        char fps_str[16], width_str[16], height_str[16];
        snprintf(fps_str, sizeof(fps_str), "%d", fps_);
        snprintf(width_str, sizeof(width_str), "%dx%d", width_, height_);

        execlp("ffmpeg", "ffmpeg",
            "-hide_banner",
            "-f", "rawvideo",
            "-pix_fmt", "bgr24",
            "-s", width_str,
            "-r", fps_str,
            "-i", "pipe:0",
            "-vcodec", "h264_ascend",
            "-rc_mode", "0",
            "-max_bit_rate", "1500",
            "-b:v", "1500k",
            "-gop", fps_str,
            "-g", fps_str,
            "-fflags", "nobuffer",
            "-flags", "low_delay",
            "-bsf:v", "h264_mp4toannexb",
            "-f", "h264",
            "pipe:1",
            NULL);

        // execlp 只有失败才会到达这里
        _exit(1);
    }

    return true;
}

void Encoder::SetNonBlocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}
