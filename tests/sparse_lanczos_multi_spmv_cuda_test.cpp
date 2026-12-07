// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi_session.h"

#include <atomic>
#include <cmath>

using namespace nvlink::math_fabric::sparse;

int main() {
    if (!cuda_spmv_available()) return 77;
    CudaLanczosDeviceTopology topology{};
    if (cuda_lanczos_query_device_topology(&topology) != CudaStatus::ok)
        return 1;
    if (topology.device_count < 2) return 77;
    // Keep this runtime test strictly two-device even on larger hosts.
    topology.device_count = 2;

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

    double concurrent[5] = {-99, -99, -99, -99, -99};
    const auto concurrent_status = csr_spmv_multi_cuda_concurrent(
        matrix, input, 5, concurrent, 5, topology, 1U << 20, 1U << 22);
    if (concurrent_status != CudaStatus::ok) return 5;
    for (std::size_t i = 0; i < 5; ++i)
        if (std::fabs(concurrent[i] - expected[i]) > 1.0e-12) return 6;

    double budget_untouched[5] = {7, 7, 7, 7, 7};
    if (csr_spmv_multi_cuda_concurrent(matrix, input, 5, budget_untouched, 5,
            topology, 1U << 20, 1) != CudaStatus::resource_limit) return 7;
    for (double value : budget_untouched) if (value != 7) return 8;

    double untouched[5] = {8, 8, 8, 8, 8};
    std::atomic_bool cancelled{true};
    if (csr_spmv_multi_cuda_concurrent(matrix, input, 5, untouched, 5,
            topology, 1U << 20, 1U << 22, &cancelled)
        != CudaStatus::cancelled) return 9;
    for (double value : untouched) if (value != 8) return 10;

    MultiGpuSpmvSession* session = nullptr;
    if (cuda_lanczos_multi_spmv_session_create(
            matrix, topology, 1U << 20, 1, &session)
        != CudaStatus::resource_limit || session != nullptr) return 11;
    if (cuda_lanczos_multi_spmv_session_create(
            matrix, topology, 1U << 20, 1U << 22, &session)
        != CudaStatus::ok || session == nullptr) return 12;
    double session_output[5] = {-77, -77, -77, -77, -77};
    if (cuda_lanczos_multi_spmv_session_apply(
            session, input, 5, session_output, 5) != CudaStatus::ok)
        return 13;
    for (std::size_t i = 0; i < 5; ++i)
        if (std::fabs(session_output[i] - expected[i]) > 1.0e-12)
            return 14;

    const double second_input[] = {-1.0, 0.25, 2.0, -0.5, 3.0};
    double second_expected[5]{};
    if (csr_spmv(matrix, second_input, 5, second_expected, 5) != Status::ok)
        return 15;
    if (cuda_lanczos_multi_spmv_session_apply(
            session, second_input, 5, session_output, 5) != CudaStatus::ok)
        return 16;
    for (std::size_t i = 0; i < 5; ++i)
        if (std::fabs(session_output[i] - second_expected[i]) > 1.0e-12)
            return 17;

    double cancelled_output[5] = {6, 6, 6, 6, 6};
    if (cuda_lanczos_multi_spmv_session_apply(
            session, input, 5, cancelled_output, 5, &cancelled)
        != CudaStatus::cancelled) return 18;
    for (double value : cancelled_output) if (value != 6) return 19;
    if (cuda_lanczos_multi_spmv_session_destroy(&session) != CudaStatus::ok
        || session != nullptr) return 20;
    return 0;
}
