// SPDX-License-Identifier: MIT
#pragma once

#include "sparse_lanczos_npu.h"

#include <cstddef>
#include <memory>
#include <string>

namespace nvlink::broker {

// Matrix-specialized Ethos-U85 CSR SpMV. The Vela command stream embeds the
// CSR matrix; the sidecar manifest binds that stream to the exact host CSR.
class EthosU85SparseSpmvExecutor final
    : public nvlink::math_fabric::sparse::NpuSpmvExecutor {
public:
    EthosU85SparseSpmvExecutor(const std::string& bundle_path,
                               const std::string& manifest_path,
                               const std::string& device_path = {},
                               std::size_t max_bundle_bytes =
                                   32U * 1024U * 1024U);
    ~EthosU85SparseSpmvExecutor() override;

    EthosU85SparseSpmvExecutor(const EthosU85SparseSpmvExecutor&) = delete;
    EthosU85SparseSpmvExecutor& operator=(const EthosU85SparseSpmvExecutor&) = delete;

    bool available() const noexcept override;
    nvlink::math_fabric::sparse::NpuSpmvStatus execute(
        nvlink::math_fabric::sparse::CsrMatrixView matrix,
        const double* input, std::size_t input_size,
        double* output, std::size_t output_size,
        double max_relative_error, std::size_t max_workspace_bytes,
        const std::atomic_bool* cancellation) noexcept override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace nvlink::broker
