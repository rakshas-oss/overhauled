// SPDX-License-Identifier: MIT
#include "sparse_lanczos_npu_solver.h"

#include <atomic>
#include <cmath>
#include <iostream>

using namespace nvlink::math_fabric::sparse;

namespace {
struct FakeNpu final : NpuSpmvExecutor {
    bool enabled{true};
    bool fail{false};
    double bias{0.0};
    bool available() const noexcept override { return enabled; }
    NpuSpmvStatus execute(CsrMatrixView matrix, const double* input,
        std::size_t input_size, double* output, std::size_t output_size,
        double, std::size_t, const std::atomic_bool* cancellation) noexcept override {
        if (cancellation && cancellation->load()) return NpuSpmvStatus::cancelled;
        if (fail) return NpuSpmvStatus::execution_error;
        if (input_size != matrix.columns || output_size != matrix.rows)
            return NpuSpmvStatus::invalid_argument;
        for (std::size_t row = 0; row < matrix.rows; ++row) {
            double sum = 0.0;
            for (std::size_t p = matrix.row_offsets[row]; p < matrix.row_offsets[row + 1]; ++p)
                sum += matrix.values[p] * input[matrix.column_indices[p]];
            output[row] = sum + bias;
        }
        return NpuSpmvStatus::ok;
    }
};

struct Storage {
    double basis[16]{};
    double work[2]{};
    double alpha[8]{};
    double beta[8]{};
    double tridiagonal[64]{};
    double eigenvectors[64]{};
    double staging[2]{};
    NpuLanczosWorkspace workspace() {
        LanczosWorkspace l{basis, 16, work, 2, alpha, 8, beta, 8,
                           tridiagonal, 64, eigenvectors, 64};
        return {l, staging, 2};
    }
};
}

int main() {
    const std::size_t offsets[] = {0, 1, 2};
    const std::uint32_t columns[] = {0, 1};
    const double values[] = {2.0, 3.0};
    const CsrMatrixView matrix{offsets, columns, values, 2, 2, 2};
    NpuLanczosOptions options;
    options.lanczos.max_iterations = 8;
    options.lanczos.tolerance = 1.0e-10;
    options.spmv.max_relative_error = 0.0;
    FakeNpu executor;
    Storage storage;
    double vector[] = {-9.0, -9.0};
    LanczosResult result{};

    if (npu_lanczos_largest_eigenpair(matrix, options, storage.workspace(),
            executor, vector, 2, result) != NpuSpmvStatus::ok
        || !result.converged || std::fabs(result.eigenvalue - 3.0) > 1.0e-10
        || result.residual_norm > 1.0e-10
        || std::fabs(std::fabs(vector[1]) - 1.0) > 1.0e-10) { std::cerr << "exact solve failed: lambda=" << result.eigenvalue << " residual=" << result.residual_norm << " converged=" << result.converged << " v=" << vector[0] << "," << vector[1] << '\n'; return 1; }

    vector[0] = vector[1] = -9.0;
    result = {};
    executor.fail = true;
    if (npu_lanczos_largest_eigenpair(matrix, options, storage.workspace(),
            executor, vector, 2, result) != NpuSpmvStatus::execution_error
        || vector[0] != -9.0 || vector[1] != -9.0 || result.iterations != 0) { std::cerr << "failure atomicity failed\n"; return 2; }

    executor.fail = false;
    executor.enabled = false;
    if (npu_lanczos_largest_eigenpair(matrix, options, storage.workspace(),
            executor, vector, 2, result) != NpuSpmvStatus::unavailable
        || vector[0] != -9.0 || vector[1] != -9.0) { std::cerr << "unavailable case failed\n"; return 3; }

    executor.enabled = true;
    executor.bias = 0.05;
    options.spmv.max_relative_error = 0.1;
    Storage approximate_storage;
    result = {};
    if (npu_lanczos_largest_eigenpair(matrix, options, approximate_storage.workspace(),
            executor, vector, 2, result) != NpuSpmvStatus::ok
        || result.converged || result.residual_norm <= options.lanczos.tolerance)
        { std::cerr << "approximate residual case failed: lambda=" << result.eigenvalue << " residual=" << result.residual_norm << " converged=" << result.converged << '\n'; return 6; }
    executor.bias = 0.0;
    options.spmv.max_relative_error = 0.0;
    vector[0] = vector[1] = -9.0;
    result = {};

    std::atomic_bool cancelled{true};
    if (npu_lanczos_largest_eigenpair(matrix, options, storage.workspace(),
            executor, vector, 2, result, &cancelled) != NpuSpmvStatus::cancelled
        || vector[0] != -9.0 || vector[1] != -9.0) { std::cerr << "cancellation case failed\n"; return 4; }

    options.lanczos.max_iterations = 0;
    if (npu_lanczos_largest_eigenpair(matrix, options, storage.workspace(),
            executor, vector, 2, result) != NpuSpmvStatus::invalid_argument) return 5;

    std::cout << "sparse_lanczos_npu_solver_test passed\n";
    return 0;
}
