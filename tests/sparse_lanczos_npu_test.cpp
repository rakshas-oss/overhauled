// SPDX-License-Identifier: MIT
#include "sparse_lanczos_npu.h"

#include <cmath>
#include <iostream>

using namespace nvlink::math_fabric::sparse;

namespace {
struct FakeNpu final : NpuSpmvExecutor {
    bool enabled{true};
    bool fail{false};
    bool available() const noexcept override { return enabled; }
    NpuSpmvStatus execute(CsrMatrixView matrix, const double* input,
        std::size_t input_size, double* output, std::size_t output_size,
        double, std::size_t, const std::atomic_bool*) noexcept override {
        if (fail) return NpuSpmvStatus::execution_error;
        if (input_size != matrix.columns || output_size != matrix.rows)
            return NpuSpmvStatus::invalid_argument;
        for (std::size_t r = 0; r < matrix.rows; ++r) {
            double sum = 0.0;
            for (std::size_t p = matrix.row_offsets[r]; p < matrix.row_offsets[r + 1]; ++p)
                sum += matrix.values[p] * input[matrix.column_indices[p]];
            output[r] = sum;
        }
        return NpuSpmvStatus::ok;
    }
};
}

int main() {
    const std::size_t offsets[] = {0, 2, 4};
    const std::uint32_t columns[] = {0, 1, 0, 1};
    const double values[] = {2.0, 1.0, 1.0, 3.0};
    const double input[] = {4.0, 5.0};
    double output[] = {-7.0, -7.0};
    const CsrMatrixView matrix{offsets, columns, values, 2, 2, 4};
    FakeNpu executor;
    double staging[] = {0.0, 0.0};
    if (csr_spmv_npu(matrix, input, 2, output, 2, staging, 2, executor)
            != NpuSpmvStatus::ok
        || output[0] != 13.0 || output[1] != 19.0) return 1;

    output[0] = output[1] = -7.0;
    if (csr_spmv_npu(matrix, input, 2, output, 2, staging, 1, executor)
            != NpuSpmvStatus::invalid_argument
        || output[0] != -7.0 || output[1] != -7.0) return 2;

    if (csr_spmv_npu(matrix, input, 2, staging, 2, staging, 2, executor)
            != NpuSpmvStatus::invalid_argument) return 3;

    output[0] = output[1] = -7.0;
    executor.fail = true;
    if (csr_spmv_npu(matrix, input, 2, output, 2, executor) != NpuSpmvStatus::execution_error
        || output[0] != -7.0 || output[1] != -7.0) return 4;

    executor.fail = false;
    executor.enabled = false;
    if (csr_spmv_npu(matrix, input, 2, output, 2, executor) != NpuSpmvStatus::unavailable)
        return 5;
    std::cout << "sparse_lanczos_npu_test passed\n";
    return 0;
}
