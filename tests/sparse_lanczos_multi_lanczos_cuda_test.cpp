// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi.h"

#include <array>
#include <atomic>
#include <cmath>

using namespace nvlink::math_fabric::sparse;

int main() {
    const std::array<std::size_t, 4> offsets{{0, 2, 5, 7}};
    const std::array<std::uint32_t, 7> columns{{0, 1, 0, 1, 2, 1, 2}};
    const std::array<double, 7> values{{2, -1, -1, 2, -1, -1, 2}};
    const CsrMatrixView matrix{offsets.data(), columns.data(), values.data(), 3, 3, 7};

    MultiGpuLanczosOptions options;
    options.lanczos.max_iterations = 8;
    options.lanczos.tolerance = 1.0e-10;
    options.lanczos.seed = 0x123456789abcdefULL;

    if (!cuda_spmv_available()) return 77;
    CudaLanczosDeviceTopology topology{};
    if (cuda_lanczos_query_device_topology(&topology) != CudaStatus::ok) return 1;
    if (topology.device_count < 2) return 77;
    topology.device_count = 2;

    std::array<double, 3> gpu{{-9, -9, -9}};
    LanczosResult result{};
    if (cuda_lanczos_multi_largest_eigenpair(
            matrix, topology, options, gpu.data(), gpu.size(), result)
        != CudaStatus::ok) return 2;
    const double expected = 2.0 + std::sqrt(2.0);
    if (!result.converged || result.iterations > 3
        || std::fabs(result.eigenvalue - expected) > 1.0e-9
        || result.residual_norm > 1.0e-9) return 3;

    std::array<double, 3> product{};
    if (csr_spmv(matrix, gpu.data(), gpu.size(), product.data(), product.size())
        != Status::ok) return 4;
    for (std::size_t i = 0; i < gpu.size(); ++i)
        if (std::fabs(product[i] - result.eigenvalue * gpu[i]) > 1.0e-8)
            return 5;

    std::array<double, 3> repeated{};
    LanczosResult repeated_result{};
    if (cuda_lanczos_multi_largest_eigenpair(
            matrix, topology, options, repeated.data(), repeated.size(), repeated_result)
        != CudaStatus::ok) return 6;
    if (repeated != gpu || repeated_result.eigenvalue != result.eigenvalue
        || repeated_result.iterations != result.iterations) return 7;

    std::array<double, 3> untouched{{7, 7, 7}};
    LanczosResult untouched_result{123, 456, 7, true};
    std::atomic_bool cancelled{true};
    if (cuda_lanczos_multi_largest_eigenpair(
            matrix, topology, options, untouched.data(), untouched.size(),
            untouched_result, &cancelled) != CudaStatus::cancelled) return 8;
    if (untouched != std::array<double, 3>{{7, 7, 7}}
        || untouched_result.eigenvalue != 123 || untouched_result.iterations != 7)
        return 9;

    MultiGpuLanczosOptions tiny = options;
    tiny.max_total_device_bytes = 1;
    if (cuda_lanczos_multi_largest_eigenpair(
            matrix, topology, tiny, untouched.data(), untouched.size(),
            untouched_result) != CudaStatus::resource_limit) return 10;
    if (untouched != std::array<double, 3>{{7, 7, 7}}) return 11;
    return 0;
}
