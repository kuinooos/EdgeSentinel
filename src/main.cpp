/**
 * @file main.cpp
 * @brief 应用入口 —— 多路视频流实时目标检测 + RTSP 推流
 *
 * 支持同时采集多路视频（摄像头/RTSP/本地文件），
 * 经 NPU 推理后分别推流到对应的 RTSP 地址。
 *
 * 用法:
 *   ./yolo_detection input1 output1 [input2 output2 ...]
 *
 * 示例:
 *   # 单路：摄像头 0 → RTSP
 *   ./yolo_detection 0 rtsp://192.168.10.12:8554/stream0
 *
 *   # 多路混合：两个摄像头 + 一路 RTSP 转推
 *   ./yolo_detection                          \
 *     0 rtsp://192.168.10.12:8554/cam0        \
 *     /dev/video2 rtsp://192.168.10.12:8554/cam1 \
 *     rtsp://admin:pass@192.168.1.100:554/h264 rtsp://192.168.10.12:8554/relay
 *
 *   # 本地视频文件
 *   ./yolo_detection test.mp4 rtsp://192.168.10.12:8554/playback
 *
 * 输入格式说明:
 *   camera://0 或 0             → 本地摄像头（自动 V4L2 曝光控制）
 *   /dev/video0                 → 摄像头设备节点
 *   rtsp://...                  → RTSP 网络流（断线自动重连）
 *   file://video.mp4            → 本地视频文件
 *   video.mp4                   → 本地视频文件（自动识别扩展名）
 */

#include <iostream>
#include <memory>
#include <csignal>
#include <vector>

#include "pipeline/pipeline.h"

// 全局指针供信号处理器访问
std::unique_ptr<Pipeline> g_pipeline;

/**
 * @brief 信号处理器：触发安全退出
 */
extern "C" void signalHandler(int signum) {
    std::cout << "\n[Main] 收到信号 " << signum << "，正在安全停止..." << std::endl;
    if (g_pipeline) {
        g_pipeline->Stop();
    }
}

/**
 * @brief 打印帮助信息
 */
static void printUsage(const char* prog) {
    std::cerr << "用法: " << prog << " <input1> <output1> [input2 output2 ...]" << std::endl;
    std::cerr << std::endl;
    std::cerr << "输入源格式:" << std::endl;
    std::cerr << "  0 或 camera://0      本地摄像头（默认 V4L2 后端 + 曝光控制）" << std::endl;
    std::cerr << "  /dev/video0          摄像头设备节点" << std::endl;
    std::cerr << "  rtsp://ip:port/path  RTSP 网络流（断线自动重连）" << std::endl;
    std::cerr << "  file.mp4             本地视频文件" << std::endl;
    std::cerr << std::endl;
    std::cerr << "输出格式:" << std::endl;
    std::cerr << "  rtsp://ip:port/path  推流到 RTSP 接收端" << std::endl;
    std::cerr << std::endl;
    std::cerr << "示例:" << std::endl;
    std::cerr << "  " << prog << " 0 rtsp://192.168.10.12:8554/live" << std::endl;
    std::cerr << "  " << prog << " 0 rtsp://10.12:8554/cam0 rtsp://10.1.100:554/h264 rtsp://10.12:8554/relay" << std::endl;
    std::cerr << "  " << prog << " camera://0 rtsp://10.12:8554/cam0 test.mp4 rtsp://10.12:8554/file" << std::endl;
}

int main(int argc, char* argv[]) {
    if (argc < 3 || (argc % 2) == 0) {
        printUsage(argv[0]);
        return -1;
    }

    // ---- 解析流配置（input/output 配对） ----
    int streamCount = (argc - 1) / 2;
    std::vector<StreamConfig> configs;
    configs.reserve(streamCount);

    for (int i = 0; i < streamCount; ++i) {
        StreamConfig cfg;
        cfg.stream_id  = i;
        cfg.input_url  = argv[1 + i * 2];
        cfg.output_url = argv[1 + i * 2 + 1];
        // 从输入源 URL 检测是否是 RTSP 文件（调整 buffer 大小）
        if (cfg.input_url.compare(0, 7, "rtsp://") == 0) {
            // RTSP 输入可能需要更大的 jitter buffer
        }
        configs.push_back(cfg);

        std::cout << "[Main] 流 " << i << ": "
                  << cfg.input_url << "  →  " << cfg.output_url << std::endl;
    }

    // ---- 注册信号处理器 ----
    std::signal(SIGINT, signalHandler);
    std::signal(SIGTERM, signalHandler);

    // ---- 构造流水线 ----
    g_pipeline = std::make_unique<Pipeline>(std::move(configs));

    // ---- 初始化 ----
    if (!g_pipeline->Init()) {
        std::cerr << "[Main] 流水线初始化失败，退出" << std::endl;
        return -1;
    }

    std::cout << "[Main] 流水线启动，共 " << streamCount << " 路流" << std::endl;

    // ---- 运行（阻塞） ----
    g_pipeline->Run();

    // ---- 清理 ----
    g_pipeline.reset();

    std::cout << "[Main] 程序安全退出" << std::endl;
    return 0;
}
