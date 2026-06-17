#pragma once
/**
 * @file ascend_context.h
 * @brief 昇腾 ACL 运行时 RAII 封装
 *
 * 将 aclInit / aclrtSetDevice / aclrtCreateContext / hi_mpi_sys_init 及
 * 其对应的清理操作统一封装为 RAII 类。
 *
 * 构造函数初始化，析构函数自动释放 —— 从此告别瀑布式错误处理。
 */

#include <cstdint>
#include <iostream>
#include "acl/acl.h"
#include "acl/dvpp/hi_media_common.h"
#include "acl/dvpp/hi_dvpp_type.h"
#include "acl/dvpp/hi_dvpp_sys.h"

class AscendContext {
public:
    /**
     * @brief 初始化昇腾运行时环境
     * @param deviceId  设备 ID（默认 0）
     *
     * 顺序：aclInit → aclrtSetDevice → aclrtCreateContext → hi_mpi_sys_init
     */
    explicit AscendContext(int32_t deviceId = 0);

    /** @brief 析构时自动按逆序释放所有资源 */
    ~AscendContext();

    // 禁止拷贝
    AscendContext(const AscendContext&) = delete;
    AscendContext& operator=(const AscendContext&) = delete;

    // 允许移动
    AscendContext(AscendContext&& other) noexcept;
    AscendContext& operator=(AscendContext&& other) noexcept;

    /** @brief 当前线程的 ACL Context（子线程需调用 SetCurrent()） */
    aclrtContext context() const { return ctx_; }

    /** @brief 运行模式（ACL_HOST / ACL_DEVICE） */
    aclrtRunMode run_mode() const { return run_mode_; }

    /** @brief 是否初始化成功 */
    bool valid() const { return valid_; }

    /** @brief 将当前 context 绑定到调用线程（每个子线程必须调用） */
    bool SetCurrent() const {
        if (!ctx_) return false;
        aclError ret = aclrtSetCurrentContext(ctx_);
        if (ret != ACL_SUCCESS) {
            std::cerr << "[AscendContext] aclrtSetCurrentContext 失败: " << ret << std::endl;
            return false;
        }
        return true;
    }

private:
    aclrtContext  ctx_       = nullptr;
    aclrtRunMode  run_mode_  = ACL_DEVICE;
    int32_t       device_id_ = 0;
    bool          valid_     = false;
    bool          media_inited_ = false;

    void Cleanup() noexcept;
};
