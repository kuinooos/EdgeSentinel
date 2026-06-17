#pragma once
/**
 * @file model.h
 * @brief 昇腾 NPU 模型管理类
 *
 * 封装模型加载/卸载、Device 内存管理、模型执行全流程。
 * 依赖 AscendContext 已初始化且当前线程已 SetCurrent()。
 */

#include <string>
#include <vector>
#include <iostream>

#include "acl/acl.h"
#include "common/types.h"

class Model {
public:
    Model() = default;
    ~Model();

    // 禁止拷贝
    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;

    // 允许移动
    Model(Model&& other) noexcept;
    Model& operator=(Model&& other) noexcept;

    /**
     * @brief 从 .om 文件加载模型
     * @param modelPath 模型文件路径
     * @return true 成功
     */
    bool Load(const std::string& modelPath);

    /**
     * @brief 卸载模型并释放 Device 内存
     */
    void Unload();

    /** @brief 执行推理 */
    bool Execute(const std::vector<uint8_t>& inputImage,
                 size_t inputWidth, size_t inputHeight,
                 std::vector<Detection>& detections,
                 int originalW, int originalH,
                 float scale, int padX, int padY);

    size_t inputSize()  const { return input_size_; }
    size_t outputSize() const { return output_size_; }
    bool   loaded()     const { return loaded_; }

    // 获取 Device 缓冲区指针（用于直接操作）
    void* devInputBuffer()  const { return dev_input_; }
    void* devOutputBuffer() const { return dev_output_; }

    // 获取 Dataset 对象（用于 Execute 调用）
    aclmdlDataset* inputDataset()  const { return input_dataset_; }
    aclmdlDataset* outputDataset() const { return output_dataset_; }

    uint32_t modelId()   const { return model_id_; }
    aclmdlDesc* modelDesc() const { return model_desc_; }

private:
    uint32_t      model_id_ = 0;
    aclmdlDesc*   model_desc_ = nullptr;

    void*   dev_input_  = nullptr;
    void*   dev_output_ = nullptr;
    size_t  input_size_  = 0;
    size_t  output_size_ = 0;

    aclmdlDataset* input_dataset_  = nullptr;
    aclmdlDataset* output_dataset_ = nullptr;

    float* host_output_ = nullptr;

    bool loaded_ = false;

    bool CreateDataset();
    void DestroyDataset();
};
