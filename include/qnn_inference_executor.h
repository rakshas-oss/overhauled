// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors

#pragma once

#include "backend_dispatch.h"

#include <memory>
#include <string>

namespace nvlink::broker {

enum class QnnTarget { Cpu, Gpu, Htp };

// Runs one fixed-shape float32 ONNX model through ONNX Runtime's Qualcomm QNN
// execution provider. HTP is the Hexagon NPU; GPU selects the Adreno backend.
class QnnInferenceExecutor final : public NpuExecutor {
public:
    QnnInferenceExecutor(std::string model_path, QnnTarget target,
                         std::string provider_library = {});
    ~QnnInferenceExecutor() override;

    QnnInferenceExecutor(const QnnInferenceExecutor&) = delete;
    QnnInferenceExecutor& operator=(const QnnInferenceExecutor&) = delete;

    bool available() const override;
    std::vector<double> run(const std::vector<double>& input) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace nvlink::broker
