// SPDX-License-Identifier: MIT
#include "sparse_lanczos_npu_solver.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace nvlink::math_fabric::sparse {
namespace {

bool checked_product(std::size_t a, std::size_t b, std::size_t& out) noexcept {
    if (a != 0 && b > std::numeric_limits<std::size_t>::max() / a) return false;
    out = a * b;
    return true;
}

bool overlaps(const void* a, std::size_t a_bytes,
              const void* b, std::size_t b_bytes) noexcept {
    if (a_bytes == 0 || b_bytes == 0) return false;
    if (!a || !b) return true;
    const auto ap = reinterpret_cast<std::uintptr_t>(a);
    const auto bp = reinterpret_cast<std::uintptr_t>(b);
    if (a_bytes > std::numeric_limits<std::uintptr_t>::max() - ap
        || b_bytes > std::numeric_limits<std::uintptr_t>::max() - bp) return true;
    return ap < bp + b_bytes && bp < ap + a_bytes;
}

double stable_norm(const double* values, std::size_t count) noexcept {
    double scale = 0.0, sum = 1.0;
    for (std::size_t i = 0; i < count; ++i) {
        const double value = std::fabs(values[i]);
        if (value == 0.0) continue;
        if (scale < value) {
            const double ratio = scale / value;
            sum = 1.0 + sum * ratio * ratio;
            scale = value;
        } else {
            const double ratio = value / scale;
            sum += ratio * ratio;
        }
    }
    return scale == 0.0 ? 0.0 : scale * std::sqrt(sum);
}

double stable_dot(const double* lhs, const double* rhs, std::size_t count) noexcept {
    long double sum = 0.0L;
    for (std::size_t i = 0; i < count; ++i)
        sum += static_cast<long double>(lhs[i]) * static_cast<long double>(rhs[i]);
    return static_cast<double>(sum);
}

std::uint64_t next_random(std::uint64_t& state) noexcept {
    state ^= state >> 12U;
    state ^= state << 25U;
    state ^= state >> 27U;
    return state * 2685821657736338717ULL;
}

bool jacobi_largest(double* matrix, double* vectors, std::size_t n,
                    double& eigenvalue, std::size_t& largest_index) noexcept {
    for (std::size_t row = 0; row < n; ++row)
        for (std::size_t column = 0; column < n; ++column)
            vectors[row * n + column] = row == column ? 1.0 : 0.0;

    for (std::size_t sweep = 0; sweep < 32; ++sweep) {
        double scale = 1.0, largest = 0.0;
        for (std::size_t p = 0; p < n; ++p) {
            scale = std::max(scale, std::fabs(matrix[p * n + p]));
            for (std::size_t q = p + 1; q < n; ++q)
                largest = std::max(largest, std::fabs(matrix[p * n + q]));
        }
        if (largest <= 8.0 * std::numeric_limits<double>::epsilon() * scale) break;
        for (std::size_t p = 0; p < n; ++p) {
            for (std::size_t q = p + 1; q < n; ++q) {
                const double apq = matrix[p * n + q];
                if (std::fabs(apq) <= 4.0 * std::numeric_limits<double>::epsilon()
                                      * scale) continue;
                const double app = matrix[p * n + p], aqq = matrix[q * n + q];
                const double tau = (aqq - app) / (2.0 * apq);
                const double t = (tau >= 0.0 ? 1.0 : -1.0)
                    / (std::fabs(tau) + std::sqrt(1.0 + tau * tau));
                const double c = 1.0 / std::sqrt(1.0 + t * t), s = t * c;
                matrix[p * n + p] = app - t * apq;
                matrix[q * n + q] = aqq + t * apq;
                matrix[p * n + q] = matrix[q * n + p] = 0.0;
                for (std::size_t k = 0; k < n; ++k) {
                    if (k == p || k == q) continue;
                    const double akp = matrix[k * n + p], akq = matrix[k * n + q];
                    matrix[k * n + p] = matrix[p * n + k] = c * akp - s * akq;
                    matrix[k * n + q] = matrix[q * n + k] = s * akp + c * akq;
                }
                for (std::size_t k = 0; k < n; ++k) {
                    const double vkp = vectors[k * n + p], vkq = vectors[k * n + q];
                    vectors[k * n + p] = c * vkp - s * vkq;
                    vectors[k * n + q] = s * vkp + c * vkq;
                }
            }
        }
    }
    largest_index = 0;
    eigenvalue = matrix[0];
    for (std::size_t i = 1; i < n; ++i) {
        if (matrix[i * n + i] > eigenvalue) {
            eigenvalue = matrix[i * n + i];
            largest_index = i;
        }
    }
    return std::isfinite(eigenvalue);
}

} // namespace

NpuSpmvStatus npu_lanczos_largest_eigenpair(
    CsrMatrixView matrix, const NpuLanczosOptions& options,
    NpuLanczosWorkspace workspace, NpuSpmvExecutor& executor,
    double* eigenvector, std::size_t eigenvector_size,
    LanczosResult& result, const std::atomic_bool* cancellation) noexcept {
    const auto& lanczos = options.lanczos;
    const auto& w = workspace.lanczos;
    if (validate_csr(matrix, true) != Status::ok)
        return NpuSpmvStatus::invalid_structure;
    if (!eigenvector || eigenvector_size != matrix.rows
        || lanczos.max_iterations == 0 || lanczos.max_iterations > kMaxLanczosIterations
        || !std::isfinite(lanczos.tolerance) || lanczos.tolerance <= 0.0
        || lanczos.tolerance >= 1.0 || lanczos.seed == 0
        || !std::isfinite(options.spmv.max_relative_error))
        return NpuSpmvStatus::invalid_argument;
    if (options.spmv.max_workspace_bytes == 0)
        return NpuSpmvStatus::invalid_argument;

    std::size_t basis_required = 0, square_required = 0;
    if (!checked_product(matrix.rows, lanczos.max_iterations, basis_required)
        || !checked_product(lanczos.max_iterations, lanczos.max_iterations, square_required)
        || basis_required > kMaxLanczosBasisElements)
        return NpuSpmvStatus::resource_limit;
    if (!w.basis || w.basis_capacity < basis_required
        || !w.work || w.work_capacity < matrix.rows
        || !w.alpha || w.alpha_capacity < lanczos.max_iterations
        || !w.beta || w.beta_capacity < lanczos.max_iterations
        || !w.tridiagonal || w.tridiagonal_capacity < square_required
        || !w.eigenvectors || w.eigenvectors_capacity < square_required
        || !workspace.spmv_staging
        || workspace.spmv_staging_capacity < matrix.rows)
        return NpuSpmvStatus::invalid_argument;

    std::size_t basis_bytes = 0, square_bytes = 0, vector_bytes = 0;
    if (!checked_product(basis_required, sizeof(double), basis_bytes)
        || !checked_product(square_required, sizeof(double), square_bytes)
        || !checked_product(matrix.rows, sizeof(double), vector_bytes))
        return NpuSpmvStatus::resource_limit;
    const std::size_t iteration_bytes = lanczos.max_iterations * sizeof(double);
    const std::array<const void*, 9> ptrs{{
        eigenvector, w.basis, w.work, w.alpha, w.beta, w.tridiagonal,
        w.eigenvectors, workspace.spmv_staging, matrix.row_offsets
    }};
    const std::array<std::size_t, 9> sizes{{
        vector_bytes, basis_bytes, vector_bytes, iteration_bytes, iteration_bytes,
        square_bytes, square_bytes, vector_bytes, (matrix.rows + 1) * sizeof(std::size_t)
    }};
    for (std::size_t i = 0; i < ptrs.size(); ++i) {
        for (std::size_t j = i + 1; j < ptrs.size(); ++j)
            if (overlaps(ptrs[i], sizes[i], ptrs[j], sizes[j]))
                return NpuSpmvStatus::invalid_argument;
        if (overlaps(ptrs[i], sizes[i], matrix.column_indices,
                     matrix.nonzeros * sizeof(std::uint32_t))
            || overlaps(ptrs[i], sizes[i], matrix.values,
                        matrix.nonzeros * sizeof(double)))
            return NpuSpmvStatus::invalid_argument;
    }
    if (cancellation && cancellation->load(std::memory_order_relaxed))
        return NpuSpmvStatus::cancelled;
    if (!executor.available()) return NpuSpmvStatus::unavailable;

    std::uint64_t random_state = lanczos.seed;
    double* first = w.basis;
    for (std::size_t i = 0; i < matrix.rows; ++i) {
        const auto bits = next_random(random_state);
        first[i] = static_cast<double>((bits >> 11U) & ((1ULL << 53U) - 1ULL))
                 / 4503599627370496.0 - 1.0;
    }
    const double initial_norm = stable_norm(first, matrix.rows);
    if (!(initial_norm > 0.0) || !std::isfinite(initial_norm))
        return NpuSpmvStatus::numeric_error;
    for (std::size_t i = 0; i < matrix.rows; ++i) first[i] /= initial_norm;

    std::size_t used = 0;
    double tail_beta = 0.0;
    for (std::size_t iteration = 0; iteration < lanczos.max_iterations; ++iteration) {
        if (cancellation && cancellation->load(std::memory_order_relaxed))
            return NpuSpmvStatus::cancelled;
        const double* q = w.basis + iteration * matrix.rows;
        const auto applied = csr_spmv_npu(
            matrix, q, matrix.rows, w.work, matrix.rows,
            workspace.spmv_staging, workspace.spmv_staging_capacity,
            executor, options.spmv, cancellation);
        if (applied != NpuSpmvStatus::ok) return applied;

        const double alpha = stable_dot(q, w.work, matrix.rows);
        if (!std::isfinite(alpha)) return NpuSpmvStatus::numeric_error;
        w.alpha[iteration] = alpha;
        for (std::size_t i = 0; i < matrix.rows; ++i) w.work[i] -= alpha * q[i];
        if (iteration != 0) {
            const double* previous = w.basis + (iteration - 1) * matrix.rows;
            for (std::size_t i = 0; i < matrix.rows; ++i)
                w.work[i] -= w.beta[iteration - 1] * previous[i];
        }
        for (unsigned pass = 0; pass < 2; ++pass) {
            for (std::size_t j = 0; j <= iteration; ++j) {
                if (cancellation && cancellation->load(std::memory_order_relaxed))
                    return NpuSpmvStatus::cancelled;
                const double* qj = w.basis + j * matrix.rows;
                const double projection = stable_dot(qj, w.work, matrix.rows);
                if (!std::isfinite(projection)) return NpuSpmvStatus::numeric_error;
                for (std::size_t i = 0; i < matrix.rows; ++i)
                    w.work[i] -= projection * qj[i];
            }
        }
        tail_beta = stable_norm(w.work, matrix.rows);
        if (!std::isfinite(tail_beta)) return NpuSpmvStatus::numeric_error;
        w.beta[iteration] = tail_beta;
        used = iteration + 1;
        const double breakdown = 64.0 * std::numeric_limits<double>::epsilon()
            * std::max(1.0, std::fabs(alpha));
        if (tail_beta <= breakdown || iteration + 1 == lanczos.max_iterations) break;
        double* next = w.basis + (iteration + 1) * matrix.rows;
        for (std::size_t i = 0; i < matrix.rows; ++i) next[i] = w.work[i] / tail_beta;
    }

    std::fill(w.tridiagonal, w.tridiagonal + square_required, 0.0);
    for (std::size_t i = 0; i < used; ++i) {
        w.tridiagonal[i * used + i] = w.alpha[i];
        if (i + 1 < used) {
            w.tridiagonal[i * used + i + 1] = w.beta[i];
            w.tridiagonal[(i + 1) * used + i] = w.beta[i];
        }
    }
    double ritz_value = 0.0;
    std::size_t largest_index = 0;
    if (!jacobi_largest(w.tridiagonal, w.eigenvectors, used,
                        ritz_value, largest_index))
        return NpuSpmvStatus::numeric_error;

    // Form and normalize the Ritz vector in the unused leading part of basis
    // only after all Krylov iterations have completed.
    std::fill(w.work, w.work + matrix.rows, 0.0);
    for (std::size_t j = 0; j < used; ++j) {
        const double coefficient = w.eigenvectors[j * used + largest_index];
        const double* q = w.basis + j * matrix.rows;
        for (std::size_t i = 0; i < matrix.rows; ++i) w.work[i] += coefficient * q[i];
    }
    const double vector_norm = stable_norm(w.work, matrix.rows);
    if (!(vector_norm > 0.0) || !std::isfinite(vector_norm))
        return NpuSpmvStatus::numeric_error;
    for (std::size_t i = 0; i < matrix.rows; ++i) w.work[i] /= vector_norm;

    // Exact CPU FP64 verification of the candidate, independent of NPU
    // quantization/calibration. Reuse spmv_staging for A*v, then calculate
    // Rayleigh quotient and residual norm in long-double accumulation.
    const auto exact = csr_spmv(matrix, w.work, matrix.rows,
                                workspace.spmv_staging, matrix.rows);
    if (exact != Status::ok) return NpuSpmvStatus::numeric_error;
    const double exact_eigenvalue = stable_dot(w.work, workspace.spmv_staging,
                                                matrix.rows);
    if (!std::isfinite(exact_eigenvalue)) return NpuSpmvStatus::numeric_error;
    for (std::size_t i = 0; i < matrix.rows; ++i)
        w.work[i] = workspace.spmv_staging[i] - exact_eigenvalue * w.work[i];
    const double exact_residual = stable_norm(w.work, matrix.rows);
    if (!std::isfinite(exact_residual)) return NpuSpmvStatus::numeric_error;
    if (cancellation && cancellation->load(std::memory_order_relaxed))
        return NpuSpmvStatus::cancelled;

    // The vector is reconstructed once more into staging so output remains
    // untouched until the entire solve and exact residual check have passed.
    std::fill(workspace.spmv_staging, workspace.spmv_staging + matrix.rows, 0.0);
    for (std::size_t j = 0; j < used; ++j) {
        const double coefficient = w.eigenvectors[j * used + largest_index];
        const double* q = w.basis + j * matrix.rows;
        for (std::size_t i = 0; i < matrix.rows; ++i)
            workspace.spmv_staging[i] += coefficient * q[i] / vector_norm;
    }
    LanczosResult staged{};
    staged.eigenvalue = exact_eigenvalue;
    staged.residual_norm = exact_residual;
    staged.iterations = used;
    staged.converged = exact_residual
        <= lanczos.tolerance * std::max(1.0, std::fabs(exact_eigenvalue));
    std::copy(workspace.spmv_staging, workspace.spmv_staging + matrix.rows, eigenvector);
    result = staged;
    return NpuSpmvStatus::ok;
}

} // namespace nvlink::math_fabric::sparse
