/**
 * @file model.cpp
 * @brief 昇腾 NPU 模型管理 - 实现
 */
#include "model.h"
#include "postprocess.h"

Model::~Model() {
    Unload();
}

Model::Model(Model&& other) noexcept
    : model_id_(other.model_id_)
    , model_desc_(other.model_desc_)
    , dev_input_(other.dev_input_)
    , dev_output_(other.dev_output_)
    , input_size_(other.input_size_)
    , output_size_(other.output_size_)
    , input_dataset_(other.input_dataset_)
    , output_dataset_(other.output_dataset_)
    , host_output_(other.host_output_)
    , loaded_(other.loaded_)
{
    other.loaded_       = false;
    other.model_desc_   = nullptr;
    other.dev_input_    = nullptr;
    other.dev_output_   = nullptr;
    other.input_dataset_  = nullptr;
    other.output_dataset_ = nullptr;
    other.host_output_    = nullptr;
}

Model& Model::operator=(Model&& other) noexcept {
    if (this != &other) {
        Unload();
        model_id_     = other.model_id_;
        model_desc_   = other.model_desc_;
        dev_input_    = other.dev_input_;
        dev_output_   = other.dev_output_;
        input_size_   = other.input_size_;
        output_size_  = other.output_size_;
        input_dataset_  = other.input_dataset_;
        output_dataset_ = other.output_dataset_;
        host_output_    = other.host_output_;
        loaded_       = other.loaded_;

        other.loaded_       = false;
        other.model_desc_   = nullptr;
        other.dev_input_    = nullptr;
        other.dev_output_   = nullptr;
        other.input_dataset_  = nullptr;
        other.output_dataset_ = nullptr;
        other.host_output_    = nullptr;
    }
    return *this;
}

bool Model::Load(const std::string& modelPath) {
    // 1. 加载模型
    aclError ret = aclmdlLoadFromFile(modelPath.c_str(), &model_id_);
    if (ret != ACL_SUCCESS) {
        std::cerr << "[Model] 模型加载失败 (" << modelPath << "): " << ret << std::endl;
        return false;
    }

    // 2. 获取模型描述
    model_desc_ = aclmdlCreateDesc();
    ret = aclmdlGetDesc(model_desc_, model_id_);
    if (ret != ACL_SUCCESS) {
        std::cerr << "[Model] aclmdlGetDesc 失败: " << ret << std::endl;
        aclmdlUnload(model_id_);
        return false;
    }

    // 3. 获取输入输出大小
    input_size_  = aclmdlGetInputSizeByIndex(model_desc_, 0);
    output_size_ = aclmdlGetOutputSizeByIndex(model_desc_, 0);

    std::cout << "[Model] 模型加载成功: " << modelPath
              << "  input=" << input_size_ << "  output=" << output_size_
              << std::endl;

    // 4. 分配 Device 内存
    ret = aclrtMalloc(&dev_input_, input_size_, ACL_MEM_MALLOC_HUGE_FIRST);
    if (ret != ACL_SUCCESS) {
        std::cerr << "[Model] 分配输入内存失败: " << ret << std::endl;
        aclmdlUnload(model_id_);
        aclmdlDestroyDesc(model_desc_);
        model_desc_ = nullptr;
        return false;
    }

    ret = aclrtMalloc(&dev_output_, output_size_, ACL_MEM_MALLOC_HUGE_FIRST);
    if (ret != ACL_SUCCESS) {
        std::cerr << "[Model] 分配输出内存失败: " << ret << std::endl;
        aclrtFree(dev_input_);
        dev_input_ = nullptr;
        aclmdlUnload(model_id_);
        aclmdlDestroyDesc(model_desc_);
        model_desc_ = nullptr;
        return false;
    }

    // 5. 创建 Dataset
    if (!CreateDataset()) {
        aclrtFree(dev_input_);   dev_input_ = nullptr;
        aclrtFree(dev_output_);  dev_output_ = nullptr;
        aclmdlUnload(model_id_);
        aclmdlDestroyDesc(model_desc_);
        model_desc_ = nullptr;
        return false;
    }

    // 6. 分配 Host 输出缓冲区
    host_output_ = new float[output_size_ / sizeof(float)];

    loaded_ = true;
    std::cout << "[Model] 模型就绪，可开始推理" << std::endl;
    return true;
}

void Model::Unload() {
    if (!loaded_) return;

    DestroyDataset();

    if (host_output_) {
        delete[] host_output_;
        host_output_ = nullptr;
    }
    if (dev_input_) {
        aclrtFree(dev_input_);
        dev_input_ = nullptr;
    }
    if (dev_output_) {
        aclrtFree(dev_output_);
        dev_output_ = nullptr;
    }
    if (model_desc_) {
        aclmdlDestroyDesc(model_desc_);
        model_desc_ = nullptr;
    }
    aclmdlUnload(model_id_);

    loaded_ = false;
    std::cout << "[Model] 模型已卸载" << std::endl;
}

bool Model::CreateDataset() {
    input_dataset_ = aclmdlCreateDataset();
    if (!input_dataset_) {
        std::cerr << "[Model] 创建 inputDataset 失败" << std::endl;
        return false;
    }
    aclDataBuffer* inputBuf = aclCreateDataBuffer(dev_input_, input_size_);
    if (!inputBuf) {
        std::cerr << "[Model] 创建 inputDataBuffer 失败" << std::endl;
        aclmdlDestroyDataset(input_dataset_);
        input_dataset_ = nullptr;
        return false;
    }
    aclmdlAddDatasetBuffer(input_dataset_, inputBuf);

    output_dataset_ = aclmdlCreateDataset();
    if (!output_dataset_) {
        std::cerr << "[Model] 创建 outputDataset 失败" << std::endl;
        aclmdlDestroyDataset(input_dataset_);
        input_dataset_ = nullptr;
        return false;
    }
    aclDataBuffer* outputBuf = aclCreateDataBuffer(dev_output_, output_size_);
    if (!outputBuf) {
        std::cerr << "[Model] 创建 outputDataBuffer 失败" << std::endl;
        aclmdlDestroyDataset(output_dataset_);
        output_dataset_ = nullptr;
        aclmdlDestroyDataset(input_dataset_);
        input_dataset_ = nullptr;
        return false;
    }
    aclmdlAddDatasetBuffer(output_dataset_, outputBuf);

    return true;
}

void Model::DestroyDataset() {
    if (input_dataset_) {
        // aclDataBuffer 不需要单独销毁，由 DestroyDataset 处理
        aclmdlDestroyDataset(input_dataset_);
        input_dataset_ = nullptr;
    }
    if (output_dataset_) {
        aclmdlDestroyDataset(output_dataset_);
        output_dataset_ = nullptr;
    }
}

bool Model::Execute(const std::vector<uint8_t>& inputImage,
                    size_t inputWidth, size_t inputHeight,
                    std::vector<Detection>& detections,
                    int originalW, int originalH,
                    float scale, int padX, int padY)
{
    if (!loaded_) return false;

    // H2D 拷贝到 Device
    aclError ret = aclrtMemcpy(dev_input_, input_size_,
                               inputImage.data(), inputImage.size(),
                               ACL_MEMCPY_HOST_TO_DEVICE);
    if (ret != ACL_SUCCESS) {
        std::cerr << "[Model] H2D 拷贝失败: " << ret << std::endl;
        return false;
    }

    // 模型执行
    ret = aclmdlExecute(model_id_, input_dataset_, output_dataset_);
    if (ret != ACL_SUCCESS) {
        std::cerr << "[Model] aclmdlExecute 失败: " << ret << std::endl;
        return false;
    }

    // D2H 拷贝结果
    ret = aclrtMemcpy(host_output_, output_size_,
                      dev_output_, output_size_,
                      ACL_MEMCPY_DEVICE_TO_HOST);
    if (ret != ACL_SUCCESS) {
        std::cerr << "[Model] D2H 拷贝失败: " << ret << std::endl;
        return false;
    }

    // 后处理
    postprocess(host_output_, originalW, originalH,
                scale, padX, padY, detections);

    return true;
}
