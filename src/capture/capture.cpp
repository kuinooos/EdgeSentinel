/**
 * @file capture.cpp
 * @brief 摄像头采集 - 实现
 */
#include "capture.h"
#include <cstdlib>  // std::system

Capture::~Capture() {
    Close();
}

bool Capture::Open(int cameraId, int width, int height, int fps) {
    camera_id_ = cameraId;

    if (!cap_.open(cameraId, cv::CAP_V4L2)) {
        std::cerr << "[Capture] V4L2 打开摄像头 " << cameraId << " 失败" << std::endl;
        return false;
    }

    cap_.set(cv::CAP_PROP_FRAME_WIDTH,  width);
    cap_.set(cv::CAP_PROP_FRAME_HEIGHT, height);
    cap_.set(cv::CAP_PROP_FPS, fps);
    cap_.set(cv::CAP_PROP_BUFFERSIZE, 1);
    cap_.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'));

    // 强制定制摄像头曝光参数
    ApplyCameraControls();

    int fourcc = static_cast<int>(cap_.get(cv::CAP_PROP_FOURCC));
    char fourcc_str[5] = {0};
    fourcc_str[0] = (fourcc >> 0) & 0xFF;
    fourcc_str[1] = (fourcc >> 8) & 0xFF;
    fourcc_str[2] = (fourcc >> 16) & 0xFF;
    fourcc_str[3] = (fourcc >> 24) & 0xFF;

    std::cout << "[Capture] 摄像头已打开: "
              << static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_WIDTH)) << "x"
              << static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_HEIGHT)) << " @ "
              << cap_.get(cv::CAP_PROP_FPS) << " fps  FOURCC=" << fourcc_str
              << std::endl;

    last_read_time_ = std::chrono::steady_clock::now();
    last_log_time_  = std::chrono::steady_clock::now();
    return true;
}

void Capture::Close() {
    if (cap_.isOpened()) {
        cap_.release();
        std::cout << "[Capture] 摄像头已关闭" << std::endl;
    }
}

FrameData Capture::Read() {
    FrameData fd;
    cv::Mat frame;

    if (!cap_.read(frame)) {
        std::cerr << "[Capture] read 失败，摄像头可能断开" << std::endl;
        cap_.release();
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        cap_.open(camera_id_, cv::CAP_V4L2);
        return fd;  // 返回空帧
    }

    if (frame.empty()) return fd;

    // 采集间隔日志
    auto readEnd = std::chrono::steady_clock::now();
    double readIntervalMs = std::chrono::duration<double, std::milli>(readEnd - last_read_time_).count();
    last_read_time_ = readEnd;
    if (readIntervalMs > 30 && frame_count_ > 0) {
        std::cout << "[Capture] 采集间隔=" << static_cast<int>(readIntervalMs)
                  << "ms (" << static_cast<int>(1000.0 / readIntervalMs) << " FPS)" << std::endl;
    }

    // 统一分辨率
    if (frame.cols != config::WIDTH || frame.rows != config::HEIGHT) {
        cv::resize(frame, frame, cv::Size(config::WIDTH, config::HEIGHT));
    }

    fd.frame         = frame.clone();
    fd.original_cols = config::WIDTH;
    fd.original_rows = config::HEIGHT;
    fd.scale         = 1.0f;
    fd.pad_x         = 0;
    fd.pad_y         = 0;
    fd.captureTime   = std::chrono::steady_clock::now();

    frame_count_++;
    LogStats();

    return fd;
}

void Capture::ApplyCameraControls() {
    std::string dev_node = "/dev/video" + std::to_string(camera_id_);
    std::system(("v4l2-ctl -d " + dev_node + " --set-ctrl=exposure_auto=1").c_str());
    std::system(("v4l2-ctl -d " + dev_node + " --set-ctrl=exposure_absolute=150").c_str());
    std::system(("v4l2-ctl -d " + dev_node + " --set-ctrl=gain=50").c_str());
}

void Capture::LogStats() {
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::seconds>(now - last_log_time_).count() >= 5) {
        fps_ = frame_count_ / 5.0;
        std::cout << "[Capture] FPS=" << fps_ << std::endl;
        frame_count_ = 0;
        last_log_time_ = now;
    }
}
