/**
 * @file source.cpp
 * @brief 统一视频采集源 - 实现
 */
#include "source.h"

CaptureSource::CaptureSource(int streamId, std::string url,
                             int width, int height, int fps)
    : stream_id_(streamId)
    , url_(std::move(url))
    , target_width_(width)
    , target_height_(height)
    , target_fps_(fps)
{
    type_ = DetectType(url_);
}

CaptureSource::~CaptureSource() {
    Close();
}

CaptureSource::Type CaptureSource::DetectType(const std::string& url) {
    // rtsp:// → RTSP 网络流
    if (url.compare(0, 7, "rtsp://") == 0 || url.compare(0, 8, "rtsps://") == 0)
        return RTSP;

    // file:// → 本地文件
    if (url.compare(0, 7, "file://") == 0)
        return FILE;

    // camera:// → 摄像头
    if (url.compare(0, 9, "camera://") == 0)
        return CAMERA;

    // /dev/video* → 摄像头设备节点
    if (url.compare(0, 5, "/dev/") == 0)
        return CAMERA;

    // 仅由数字组成 → 摄像头索引
    bool allDigits = !url.empty() && url.find_first_not_of("0123456789") == std::string::npos;
    if (allDigits)
        return CAMERA;

    // 有文件扩展名 → 本地文件
    std::string ext;
    size_t dot = url.find_last_of('.');
    if (dot != std::string::npos) {
        ext = url.substr(dot);
        for (auto& c : ext) c = tolower(c);
    }
    if (ext == ".mp4" || ext == ".avi" || ext == ".mkv" || ext == ".mov" ||
        ext == ".flv" || ext == ".m4v" || ext == ".h264" || ext == ".264")
        return FILE;

    // 默认当摄像头处理（OpenCV 会自己判断）
    return CAMERA;
}

bool CaptureSource::Open() {
    std::string open_url = url_;

    // 去掉 camera:// 前缀
    if (open_url.compare(0, 9, "camera://") == 0)
        open_url = open_url.substr(9);

    // 去掉 file:// 前缀
    if (open_url.compare(0, 7, "file://") == 0)
        open_url = open_url.substr(7);

    std::cout << "[" << label() << "] 打开中..." << std::endl;

    // OpenCV VideoCapture 统一处理
    if (type_ == CAMERA) {
        // 摄像头用 V4L2 后端
        int camId = std::stoi(open_url);
        if (!cap_.open(camId, cv::CAP_V4L2)) {
            std::cerr << "[" << label() << "] V4L2 打开失败" << std::endl;
            return false;
        }
        cap_.set(cv::CAP_PROP_FRAME_WIDTH,  target_width_);
        cap_.set(cv::CAP_PROP_FRAME_HEIGHT, target_height_);
        cap_.set(cv::CAP_PROP_FPS, target_fps_);
        cap_.set(cv::CAP_PROP_BUFFERSIZE, 1);
        cap_.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'));
        ApplyV4L2Controls();
    } else {
        // RTSP 或文件用默认后端
        if (!cap_.open(open_url)) {
            std::cerr << "[" << label() << "] 打开失败" << std::endl;
            return false;
        }
    }

    // 打印实际参数
    int fourcc = static_cast<int>(cap_.get(cv::CAP_PROP_FOURCC));
    char fourcc_str[5] = {0};
    if (fourcc != 0) {
        fourcc_str[0] = (fourcc >> 0) & 0xFF;
        fourcc_str[1] = (fourcc >> 8) & 0xFF;
        fourcc_str[2] = (fourcc >> 16) & 0xFF;
        fourcc_str[3] = (fourcc >> 24) & 0xFF;
    }

    std::cout << "[" << label() << "] 已打开: "
              << static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_WIDTH)) << "x"
              << static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_HEIGHT)) << " @ "
              << cap_.get(cv::CAP_PROP_FPS) << " fps"
              << (fourcc ? "  FOURCC=" : "") << fourcc_str
              << std::endl;

    last_read_time_ = std::chrono::steady_clock::now();
    last_log_time_  = std::chrono::steady_clock::now();
    return true;
}

void CaptureSource::Close() {
    if (cap_.isOpened()) {
        cap_.release();
        std::cout << "[" << label() << "] 已关闭" << std::endl;
    }
}

FrameData CaptureSource::Read() {
    FrameData fd;
    fd.stream_id = stream_id_;
    cv::Mat frame;

    if (!cap_.read(frame)) {
        std::cerr << "[" << label() << "] read 失败";

        // RTSP 断流自动重连
        if (type_ == RTSP) {
            std::cerr << "，5 秒后重连..." << std::endl;
            cap_.release();
            std::this_thread::sleep_for(std::chrono::seconds(5));

            std::string open_url = url_;
            if (open_url.compare(0, 9, "camera://") == 0)
                open_url = open_url.substr(9);
            cap_.open(open_url);

            if (cap_.isOpened())
                std::cout << "[" << label() << "] 重连成功" << std::endl;
            else
                std::cerr << "[" << label() << "] 重连失败" << std::endl;
        } else if (type_ == CAMERA) {
            std::cerr << "，重试中..." << std::endl;
            cap_.release();
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            int camId = std::stoi(url_.substr(0, url_.find_first_not_of("0123456789")));
            cap_.open(camId, cv::CAP_V4L2);
        } else {
            std::cerr << "，文件结束" << std::endl;
        }
        return fd;
    }

    if (frame.empty()) return fd;

    // 采集间隔日志
    auto readEnd = std::chrono::steady_clock::now();
    double readIntervalMs = std::chrono::duration<double, std::milli>(readEnd - last_read_time_).count();
    last_read_time_ = readEnd;
    if (readIntervalMs > 40 && frame_count_ > 0) {
        std::cout << "[" << label() << "] 采集间隔=" << static_cast<int>(readIntervalMs)
                  << "ms (" << static_cast<int>(1000.0 / readIntervalMs) << " FPS)" << std::endl;
    }

    // 统一分辨率
    if (frame.cols != target_width_ || frame.rows != target_height_) {
        cv::resize(frame, frame, cv::Size(target_width_, target_height_));
    }

    fd.frame         = frame.clone();
    fd.original_cols = target_width_;
    fd.original_rows = target_height_;
    fd.scale         = 1.0f;
    fd.pad_x         = 0;
    fd.pad_y         = 0;
    fd.captureTime   = std::chrono::steady_clock::now();

    frame_count_++;
    LogStats();

    return fd;
}

std::string CaptureSource::label() const {
    std::string typeStr;
    switch (type_) {
        case CAMERA: typeStr = "Cam"; break;
        case RTSP:   typeStr = "RTSP"; break;
        case FILE:   typeStr = "File"; break;
        default:     typeStr = "Src"; break;
    }
    // 截短 URL 用于显示
    std::string shortUrl = url_;
    if (shortUrl.size() > 40)
        shortUrl = shortUrl.substr(0, 37) + "...";
    return typeStr + ":" + std::to_string(stream_id_) + " " + shortUrl;
}

void CaptureSource::ApplyV4L2Controls() {
    if (type_ != CAMERA) return;

    // 从 url 中提取数字 ID
    std::string idStr;
    for (char c : url_) {
        if (isdigit(c)) idStr += c;
        else if (!idStr.empty()) break;
    }
    if (idStr.empty()) idStr = "0";

    std::string dev_node = "/dev/video" + idStr;
    std::system(("v4l2-ctl -d " + dev_node + " --set-ctrl=exposure_auto=1 2>/dev/null").c_str());
    std::system(("v4l2-ctl -d " + dev_node + " --set-ctrl=exposure_absolute=150 2>/dev/null").c_str());
    std::system(("v4l2-ctl -d " + dev_node + " --set-ctrl=gain=50 2>/dev/null").c_str());
}

void CaptureSource::LogStats() {
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::seconds>(now - last_log_time_).count() >= 5) {
        fps_ = frame_count_ / 5.0;
        std::cout << "[" << label() << "] FPS=" << fps_ << std::endl;
        frame_count_ = 0;
        last_log_time_ = now;
    }
}
