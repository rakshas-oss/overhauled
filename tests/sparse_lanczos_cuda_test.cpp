// SPDX-License-Identifier: MIT
#include "sparse_lanczos_cuda.h"

#include <array>
#include <cmath>

using namespace nvlink::math_fabric::sparse;

int main() {
    if (!cuda_spmv_available()) return 77;

    // A = [2 -1 0; -1 2 -1; 0 -1 2], lambda_max = 2 + sqrt(2).
    const std::array<std::size_t, 4> offsets{{0, 2, 5, 7}};
    const std::array<std::uint32_t, 7> columns{{0, 1, 0, 1, 2, 1, 2}};
    std::array<double, 7> values{{2, -1, -1, 2, -1, -1, 2}};
    const CsrMatrixView matrix{offsets.data(), columns.data(), values.data(), 3, 3, 7};

    CudaLanczosOptions options;
    options.lanczos.max_iterations = 8;
    options.lanczos.tolerance = 1.0e-10;
    options.lanczos.seed = 0x123456789abcdefULL;

    // These argument-validation paths do not require a physical CUDA device.
    // Keep exercising them on toolkit-only CI runners.
    CudaLanczosOptions too_small = options;
    too_small.max_device_bytes = 128;
    std::array<double, 3> unchanged{{17.0, 17.0, 17.0}};
    LanczosResult rejected;
    if (cuda_lanczos_largest_eigenpair(matrix, too_small, unchanged.data(),
        unchanged.size(), rejected) != CudaStatus::resource_limit) return 7;
    if (unchanged != std::array<double, 3>{{17.0, 17.0, 17.0}}) return 8;

    const auto matrix_values_before = values;
    LanczosResult aliased_result;
    if (cuda_lanczos_largest_eigenpair(matrix, options, values.data(), 3,
        aliased_result) != CudaStatus::invalid_argument) return 9;
    if (values != matrix_values_before) return 10;

    // CUDA toolkit compilation does not imply a GPU is attached to the runner.
    // Skip only the hardware-dependent solve after the host-side checks above.
    if (!cuda_spmv_available()) return 77;

    std::array<double, 3> gpu{{-9.0, -9.0, -9.0}};
    LanczosResult result;
    if (cuda_lanczos_largest_eigenpair(matrix, options, gpu.data(), gpu.size(), result)
        != CudaStatus::ok) return 1;
    if (!result.converged || result.iterations > 3
        || std::fabs(result.eigenvalue - (2.0 + std::sqrt(2.0))) > 1.0e-9
        || result.residual_norm > 1.0e-9) return 2;

    std::array<double, 3> product{};
    if (csr_spmv(matrix, gpu.data(), gpu.size(), product.data(), product.size())
        != Status::ok) return 3;
    for (std::size_t i = 0; i < gpu.size(); ++i)
        if (std::fabs(product[i] - result.eigenvalue * gpu[i]) > 1.0e-8) return 4;

    std::array<double, 3> repeated{};
    LanczosResult repeated_result;
    if (cuda_lanczos_largest_eigenpair(matrix, options, repeated.data(),
        repeated.size(), repeated_result) != CudaStatus::ok) return 5;
    if (repeated_result.iterations != result.iterations
        || repeated_result.eigenvalue != result.eigenvalue
        || repeated != gpu) return 6;

    // The bounded allocator rejects an undersized device budget without
    // modifying caller output.
    CudaLanczosOptions too_small = options;
    too_small.max_device_bytes = 128;
    std::array<double, 3> unchanged{{17.0, 17.0, 17.0}};
    LanczosResult rejected;
    if (cuda_lanczos_largest_eigenpair(matrix, too_small, unchanged.data(),
        unchanged.size(), rejected) != CudaStatus::resource_limit) return 7;
    if (unchanged != std::array<double, 3>{{17.0, 17.0, 17.0}}) return 8;

    // Reject output that aliases the caller-owned CSR matrix.
    const auto matrix_values_before = values;
    LanczosResult aliased_result;
    if (cuda_lanczos_largest_eigenpair(matrix, options, values.data(), 3,
        aliased_result) != CudaStatus::invalid_argument) return 9;
    if (values != matrix_values_before) return 10;


    return 0;
}
