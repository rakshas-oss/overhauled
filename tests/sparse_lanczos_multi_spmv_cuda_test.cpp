// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi_spmv.h"

#include <atomic>
#include <cmath>

using namespace nvlink::math_fabric::sparse;

int main() {
    if (!cuda_spmv_available()) return 77;
    CudaLanczosDeviceTopology topology{};
    if (cuda_lanczos_query_device_topology(&topology) != CudaStatus::ok)
        return 1;
    if (topology.device_count < 2) return 77;

    const std::size_t offsets[] = {0, 2, 5, 8, 11, 13};
    const std::uint32_t columns[] = {0, 1, 0, 1, 2, 1, 2, 3, 2, 3, 4, 3, 4};
    const double values[] = {2, 1, 1, 2, 1, 1, 2, 1, 1, 2, 1, 1, 2};
    const CsrMatrixView matrix{offsets, columns, values, 5, 5, 13};
    const double input[] = {1.0, -2.0, 0.5, 3.0, -1.0};
    double expected[5]{};
    double actual[5]{-99, -99, -99, -99, -99};
    if (csr_spmv(matrix, input, 5, expected, 5) != Status::ok) return 2;

    const auto status = csr_spmv_multi_cuda(
        matrix, input, 5, actual, 5, topology, 1U << 20);
    if (status != CudaStatus::ok) return 3;
    for (std::size_t i = 0; i < 5; ++i)
        if (std::fabs(actual[i] - expected[i]) > 1.0e-12) return 4;

    double untouched[5] = {7, 7, 7, 7, 7};
    std::atomic_bool cancelled{true};
    if (csr_spmv_multi_cuda(matrix, input, 5, untouched, 5, topology,
            1U << 20, &cancelled) != CudaStatus::cancelled) return 5;
    for (double value : untouched) if (value != 7) return 6;
    return 0;
}
