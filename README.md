# EdgeSentinel

面向有鹿AI130智能巡扫机器人的边缘视频感知系统。基于华为昇腾 Atlas 200I A2 边缘计算平台，实现多路视频流的实时采集、NPU 硬件加速推理、H.264 硬编码与低延迟 RTSP 推流。

## 项目结构

```
src/
├── main.cpp                     # 应用入口
├── config/config.h              # 全局配置常量
├── common/
│   ├── types.h                 # 核心数据结构
│   └── safe_queue.h            # 线程安全有界阻塞队列
├── runtime/
│   ├── ascend_context.h/.cpp   # 昇腾 ACL 运行时 RAII 封装
├── capture/
│   ├── source.h/.cpp           # 统一视频采集源（摄像头/RTSP/文件）
│   └── capture.h/.cpp          # 早期独立摄像头采集类
├── inference/
│   ├── model.h/.cpp            # NPU 模型管理
│   └── postprocess.h/.cpp      # YOLOv8 后处理（Cache-Friendly + Batched NMS）
├── pipeline/
│   ├── pipeline.h/.cpp         # 流水线调度器
│   └── stream_sink.h/.cpp      # 单路编码推流封装
└── encoder/
    ├── encoder.h/.cpp          # FFmpeg 硬件编码子进程
    └── streamer.h/.cpp         # RTSP 推流模块
```

## 核心能力

- **多源输入**：摄像头（V4L2）、RTSP 网络流、本地视频文件
- **多路并发**：N 路视频流独立采集、编码、推流
- **NPU 推理**：YOLOv8n 模型在昇腾 NPU 上实时目标检测
- **硬件编码**：FFmpeg + h264_ascend H.264 硬件编码
- **RTSP 推流**：低延迟 RTP 推流到 RTSP 服务器

## 快速开始

```bash
# 编译
cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)

# 运行
export LD_LIBRARY_PATH=/usr/local/Ascend/ascend-toolkit/7.0.0/aarch64-linux/lib64
./yolo_detection 0 rtsp://192.168.10.12:8554/live
```
