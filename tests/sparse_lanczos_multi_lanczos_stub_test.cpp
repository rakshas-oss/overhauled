// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi.h"

#include <array>

using namespace nvlink::math_fabric::sparse;

int main() {
    const std::size_t offsets[] = {0, 1, 2};
    const std::uint32_t columns[] = {0, 1};
    const double values[] = {1.0, 2.0};
    const CsrMatrixView matrix{offsets, columns, values, 2, 2, 2};
    CudaLanczosDeviceTopology topology{};
    topology.device_count = 2;
    MultiGpuLanczosOptions options{};
    std::array<double, 2> output{{5.0, 5.0}};
    LanczosResult result{};
    if (cuda_lanczos_multi_largest_eigenpair(
            matrix, topology, options, output.data(), output.size(), result)
        != CudaStatus::unavailable) return 1;
    if (output != std::array<double, 2>{{5.0, 5.0}}) return 2;
    return 0;
}
