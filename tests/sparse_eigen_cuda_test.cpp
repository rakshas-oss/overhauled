// SPDX-License-Identifier: MIT
#include "sparse_eigen_cuda.h"

#include <array>
#include <cmath>

using namespace nvlink::math_fabric::sparse;

int main() {
    if (!cuda_spmv_available()) return 77;
    const std::array<std::size_t, 4> offsets{{0, 2, 5, 7}};
    const std::array<std::uint32_t, 7> columns{{0, 1, 0, 1, 2, 1, 2}};
    const std::array<double, 7> values{{2, -1, -1, 2, -1, -1, 2}};
    const CsrMatrixView matrix{offsets.data(), columns.data(), values.data(), 3, 3, 7};
    const std::array<double, 3> input{{1.0, 2.0, 3.0}};
    std::array<double, 3> cpu{};
    std::array<double, 3> gpu{{-7.0, -7.0, -7.0}};
    if (csr_spmv(matrix, input.data(), input.size(), cpu.data(), cpu.size()) != Status::ok)
        return 1;
    if (csr_spmv_cuda(matrix, input.data(), input.size(), gpu.data(), gpu.size())
        != CudaStatus::ok) return 2;
    for (std::size_t i = 0; i < gpu.size(); ++i)
        if (std::fabs(gpu[i] - cpu[i]) > 1.0e-12) return 3;

    std::array<double, 3> unchanged{{11.0, 11.0, 11.0}};
    const std::array<double, 3> bad_input{{1.0, NAN, 3.0}};
    if (csr_spmv_cuda(matrix, bad_input.data(), bad_input.size(),
                      unchanged.data(), unchanged.size()) != CudaStatus::invalid_argument)
        return 4;
    if (unchanged != std::array<double, 3>{{11.0, 11.0, 11.0}}) return 5;
    return 0;
}
