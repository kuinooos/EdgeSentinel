/**
 * @file ascend_context.cpp
 * @brief 昇腾 ACL 运行时 RAII 封装 - 实现
 */
#include "ascend_context.h"

AscendContext::AscendContext(int32_t deviceId)
    : device_id_(deviceId)
{
    // 1. aclInit
    aclError ret = aclInit(nullptr);
    if (ret != ACL_SUCCESS) {
        std::cerr << "[AscendContext] aclInit 失败: " << ret << std::endl;
        return;
    }

    // 2. 获取运行模式
    aclrtGetRunMode(&run_mode_);

    // 3. aclrtSetDevice
    ret = aclrtSetDevice(device_id_);
    if (ret != ACL_SUCCESS) {
        std::cerr << "[AscendContext] aclrtSetDevice 失败: " << ret << std::endl;
        aclFinalize();
        return;
    }

    // 4. aclrtCreateContext
    ret = aclrtCreateContext(&ctx_, device_id_);
    if (ret != ACL_SUCCESS) {
        std::cerr << "[AscendContext] aclrtCreateContext 失败: " << ret << std::endl;
        aclrtResetDevice(device_id_);
        aclFinalize();
        return;
    }

    // 5. hi_mpi_sys_init（DVPP 媒体系统初始化）
    if (hi_mpi_sys_init() != HI_SUCCESS) {
        std::cerr << "[AscendContext] hi_mpi_sys_init 失败" << std::endl;
        aclrtDestroyContext(ctx_);
        ctx_ = nullptr;
        aclrtResetDevice(device_id_);
        aclFinalize();
        return;
    }
    media_inited_ = true;
    valid_ = true;

    std::cout << "[AscendContext] 昇腾运行时初始化成功 (device=" << device_id_
              << ", runMode=" << (run_mode_ == ACL_DEVICE ? "DEVICE" : "HOST") << ")"
              << std::endl;
}

AscendContext::~AscendContext() {
    Cleanup();
}

AscendContext::AscendContext(AscendContext&& other) noexcept
    : ctx_(other.ctx_)
    , run_mode_(other.run_mode_)
    , device_id_(other.device_id_)
    , valid_(other.valid_)
    , media_inited_(other.media_inited_)
{
    other.ctx_       = nullptr;
    other.valid_     = false;
    other.media_inited_ = false;
}

AscendContext& AscendContext::operator=(AscendContext&& other) noexcept {
    if (this != &other) {
        Cleanup();
        ctx_          = other.ctx_;
        run_mode_     = other.run_mode_;
        device_id_    = other.device_id_;
        valid_        = other.valid_;
        media_inited_ = other.media_inited_;
        other.ctx_       = nullptr;
        other.valid_     = false;
        other.media_inited_ = false;
    }
    return *this;
}

void AscendContext::Cleanup() noexcept {
    if (media_inited_) {
        hi_mpi_sys_exit();
        media_inited_ = false;
    }
    if (ctx_) {
        aclrtDestroyContext(ctx_);
        ctx_ = nullptr;
    }
    aclrtResetDevice(device_id_);
    aclFinalize();
    valid_ = false;
    std::cout << "[AscendContext] 昇腾资源已释放" << std::endl;
}
