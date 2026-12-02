// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors

#include "qnn_inference_executor.h"

#include <onnxruntime_cxx_api.h>

#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace nvlink::broker {
namespace {
constexpr const char* kQnnProvider = "QNNExecutionProvider";

Ort::ConstEpDevice find_qnn_device(const std::vector<Ort::ConstEpDevice>& devices,
                                   QnnTarget target) {
    const auto desired = target == QnnTarget::Gpu ? OrtHardwareDeviceType_GPU
                                                   : OrtHardwareDeviceType_NPU;
    for (const auto& device : devices) {
        if (std::string(device.EpName()) == kQnnProvider &&
            device.Device().Type() == desired) {
            return device;
        }
    }
    throw std::runtime_error(target == QnnTarget::Gpu
        ? "ONNX Runtime QNN provider did not expose a Qualcomm GPU device"
        : "ONNX Runtime QNN provider did not expose a Qualcomm HTP/NPU device");
}

std::vector<int64_t> input_shape(const Ort::Session& session, std::size_t input_count) {
    auto info = session.GetInputTypeInfo(0).GetTensorTypeAndShapeInfo();
    if (info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
        throw std::runtime_error("QNN broker models must accept one float32 tensor");
    }
    auto shape = info.GetShape();
    if (shape.empty()) throw std::runtime_error("QNN model input must have a tensor shape");

    std::size_t fixed_elements = 1;
    std::size_t dynamic_dimensions = 0;
    std::size_t dynamic_index = 0;
    for (std::size_t i = 0; i < shape.size(); ++i) {
        if (shape[i] < 0) {
            ++dynamic_dimensions;
            dynamic_index = i;
        } else {
            const auto dimension = static_cast<std::size_t>(shape[i]);
            if (dimension != 0 && fixed_elements >
                    std::numeric_limits<std::size_t>::max() / dimension) {
                throw std::runtime_error("QNN model input shape is too large");
            }
            fixed_elements *= dimension;
        }
    }
    if (dynamic_dimensions > 1 || fixed_elements == 0 || input_count % fixed_elements != 0) {
        throw std::runtime_error(
            "input length does not match the model's fixed shape (at most one dynamic dimension is supported)");
    }
    if (dynamic_dimensions == 1) {
        const auto value = input_count / fixed_elements;
        if (value == 0 || value > static_cast<std::size_t>(std::numeric_limits<int64_t>::max())) {
            throw std::runtime_error("QNN input length is outside the supported shape range");
        }
        shape[dynamic_index] = static_cast<int64_t>(value);
    } else if (fixed_elements != input_count) {
        throw std::runtime_error("input length does not match the model's fixed input shape");
    }
    return shape;
}
} // namespace

struct QnnInferenceExecutor::Impl {
    Impl(const std::string& model_path, QnnTarget target, const std::string& provider_library)
        : env(ORT_LOGGING_LEVEL_WARNING, "Overhauled.QNN") {
        Ort::SessionOptions options;
        options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        options.SetIntraOpNumThreads(1);
        options.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
        options.DisableMemPattern();

        if (target != QnnTarget::Cpu) {
            const std::string library = provider_library.empty()
                ? "onnxruntime_providers_qnn.dll" : provider_library;
            env.RegisterExecutionProviderLibrary(
                kQnnProvider, std::filesystem::path(library).native());
            provider_registered = true;

            auto devices = env.GetEpDevices();
            auto selected = find_qnn_device(devices, target);
            std::array<Ort::ConstEpDevice, 1> selected_devices{selected};
            Ort::KeyValuePairs ep_options;
            options.AppendExecutionProvider_V2(env, selected_devices, ep_options);

            // Never report accelerator execution if unsupported operators ran
            // silently on the CPU provider. The broker can retry the same
            // model through its explicit CPU executor when policy permits.
            options.AddConfigEntry("session.disable_cpu_ep_fallback", "1");
        }

        session = std::make_unique<Ort::Session>(
            env, std::filesystem::path(model_path).c_str(), options);
        if (session->GetInputCount() != 1 || session->GetOutputCount() != 1) {
            throw std::runtime_error("QNN broker models must have exactly one input and one output");
        }
        auto output_info = session->GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo();
        if (output_info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            throw std::runtime_error("QNN broker models must return one float32 tensor");
        }
    }

    ~Impl() {
        session.reset();
        if (provider_registered) {
            try { env.UnregisterExecutionProviderLibrary(kQnnProvider); } catch (...) {}
        }
    }

    Ort::Env env;
    std::unique_ptr<Ort::Session> session;
    std::mutex run_mutex;
    bool provider_registered = false;
};

QnnInferenceExecutor::QnnInferenceExecutor(std::string model_path, QnnTarget target,
                                           std::string provider_library)
    : impl_(std::make_unique<Impl>(model_path, target, provider_library)) {}

QnnInferenceExecutor::~QnnInferenceExecutor() = default;

bool QnnInferenceExecutor::available() const { return impl_ && impl_->session != nullptr; }

std::vector<double> QnnInferenceExecutor::run(const std::vector<double>& input) {
    if (!available()) throw std::runtime_error("QNN inference session is unavailable");
    if (input.empty()) throw std::runtime_error("QNN inference input cannot be empty");

    std::vector<float> values;
    values.reserve(input.size());
    for (double value : input) {
        if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
            throw std::runtime_error("QNN inference input must contain finite float32 values");
        }
        values.push_back(static_cast<float>(value));
    }
    auto shape = input_shape(*impl_->session, values.size());
    auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    auto tensor = Ort::Value::CreateTensor<float>(
        memory, values.data(), values.size(), shape.data(), shape.size());
    Ort::AllocatorWithDefaultOptions allocator;
    const auto input_name = impl_->session->GetInputNameAllocated(0, allocator);
    const auto output_name = impl_->session->GetOutputNameAllocated(0, allocator);
    const char* input_names[] = {input_name.get()};
    const char* output_names[] = {output_name.get()};

    std::lock_guard<std::mutex> lock(impl_->run_mutex);
    auto outputs = impl_->session->Run(Ort::RunOptions{nullptr}, input_names, &tensor, 1,
                                       output_names, 1);
    auto info = outputs.front().GetTensorTypeAndShapeInfo();
    const std::size_t count = info.GetElementCount();
    const float* data = outputs.front().GetTensorData<float>();
    std::vector<double> result;
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i) result.push_back(static_cast<double>(data[i]));
    return result;
}

} // namespace nvlink::broker
