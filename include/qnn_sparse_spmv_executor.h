// SPDX-License-Identifier: MIT
#pragma once

#include "sparse_lanczos_npu.h"

#include <memory>
#include <string>

#if defined(OVERHAULED_HAS_QNN_SPARSE_SPMV)
namespace nvlink::math_fabric::sparse {

// Executes a matrix-specialized, fixed-shape ONNX CSR-SpMV graph through
// ONNX Runtime's Qualcomm QNN HTP execution provider. The graph and manifest
// are generated offline; no graph compilation occurs in the Lanczos hot path.
class QnnHtpSparseSpmvExecutor final : public NpuSpmvExecutor {
public:
    QnnHtpSparseSpmvExecutor(const std::string& model_path,
                             const std::string& manifest_path,
                             const std::string& provider_library = {});
    ~QnnHtpSparseSpmvExecutor() override;

    QnnHtpSparseSpmvExecutor(const QnnHtpSparseSpmvExecutor&) = delete;
    QnnHtpSparseSpmvExecutor& operator=(const QnnHtpSparseSpmvExecutor&) = delete;

    bool available() const noexcept override;
    NpuSpmvStatus execute(
        CsrMatrixView matrix, const double* input, std::size_t input_size,
        double* output, std::size_t output_size,
        double max_relative_error, std::size_t max_workspace_bytes,
        const std::atomic_bool* cancellation) noexcept override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace nvlink::math_fabric::sparse
#endif // OVERHAULED_HAS_QNN_SPARSE_SPMV
