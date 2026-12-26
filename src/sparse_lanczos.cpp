// SPDX-License-Identifier: MIT
#include "sparse_lanczos.h"
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
#include "overhauled_core.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace nvlink::math_fabric::sparse {
namespace {

bool checked_product(std::size_t a, std::size_t b, std::size_t& product) noexcept {
    if (a != 0 && b > std::numeric_limits<std::size_t>::max() / a) return false;
    product = a * b;
    return true;
}

#ifndef OVERHAULED_RUST_PORTABLE_RUNTIME
double stable_norm(const double* values, std::size_t count) noexcept {
    double scale = 0.0;
    double sum = 1.0;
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

#endif

double stable_dot(const double* lhs, const double* rhs, std::size_t count) noexcept {
    long double sum = 0.0L;
    for (std::size_t i = 0; i < count; ++i)
        sum += static_cast<long double>(lhs[i]) * static_cast<long double>(rhs[i]);
    return static_cast<double>(sum);
}

#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
extern "C" double oh_lanczos_dot(const double* lhs, const double* rhs, std::size_t count) noexcept {
    return stable_dot(lhs, rhs, count);
}
extern "C" std::uint8_t oh_lanczos_spmv(const void* context, const double* input,
                                       std::size_t rows, double* output) noexcept {
    const auto& matrix = *static_cast<const CsrMatrixView*>(context);
    return static_cast<std::uint8_t>(csr_spmv(matrix, input, rows, output, rows));
}
#else
std::uint64_t next_random(std::uint64_t& state) noexcept {
    state ^= state >> 12U;
    state ^= state << 25U;
    state ^= state >> 27U;
    return state * 2685821657736338717ULL;
}

bool jacobi_largest(double* matrix, double* vectors, std::size_t n,
                    double& eigenvalue, std::size_t& largest_index) noexcept {
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t column = 0; column < n; ++column)
            vectors[row * n + column] = row == column ? 1.0 : 0.0;
    }

    const std::size_t max_sweeps = 32;
    for (std::size_t sweep = 0; sweep < max_sweeps; ++sweep) {
        double diagonal_scale = 1.0;
        double largest_off_diagonal = 0.0;
        for (std::size_t p = 0; p < n; ++p) {
            diagonal_scale = std::max(diagonal_scale, std::fabs(matrix[p * n + p]));
            for (std::size_t q = p + 1; q < n; ++q)
                largest_off_diagonal = std::max(largest_off_diagonal,
                                                std::fabs(matrix[p * n + q]));
        }
        if (largest_off_diagonal <= 8.0 * std::numeric_limits<double>::epsilon()
                                      * diagonal_scale)
            break;

        for (std::size_t p = 0; p < n; ++p) {
            for (std::size_t q = p + 1; q < n; ++q) {
                const double apq = matrix[p * n + q];
                if (std::fabs(apq) <= 4.0 * std::numeric_limits<double>::epsilon()
                                      * diagonal_scale)
                    continue;
                const double app = matrix[p * n + p];
                const double aqq = matrix[q * n + q];
                const double tau = (aqq - app) / (2.0 * apq);
                const double t = (tau >= 0.0 ? 1.0 : -1.0)
                    / (std::fabs(tau) + std::sqrt(1.0 + tau * tau));
                const double c = 1.0 / std::sqrt(1.0 + t * t);
                const double s = t * c;

                matrix[p * n + p] = app - t * apq;
                matrix[q * n + q] = aqq + t * apq;
                matrix[p * n + q] = 0.0;
                matrix[q * n + p] = 0.0;
                for (std::size_t k = 0; k < n; ++k) {
                    if (k == p || k == q) continue;
                    const double akp = matrix[k * n + p];
                    const double akq = matrix[k * n + q];
                    matrix[k * n + p] = c * akp - s * akq;
                    matrix[p * n + k] = matrix[k * n + p];
                    matrix[k * n + q] = s * akp + c * akq;
                    matrix[q * n + k] = matrix[k * n + q];
                }
                for (std::size_t k = 0; k < n; ++k) {
                    const double vkp = vectors[k * n + p];
                    const double vkq = vectors[k * n + q];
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
#endif

} // namespace

Status lanczos_largest_eigenpair(CsrMatrixView matrix,
                                const LanczosOptions& options,
                                LanczosWorkspace workspace,
                                double* eigenvector,
                                std::size_t eigenvector_size,
                                LanczosResult& result) noexcept {
    result = {};
    const Status matrix_status = validate_csr(matrix, true);
    if (matrix_status != Status::ok) return matrix_status;
    if (options.max_iterations == 0 || options.max_iterations > kMaxLanczosIterations
        || !std::isfinite(options.tolerance) || options.tolerance <= 0.0
        || options.tolerance >= 1.0 || eigenvector == nullptr
        || eigenvector_size != matrix.rows || options.seed == 0)
        return Status::invalid_argument;

    std::size_t basis_required = 0, square_required = 0;
    if (!checked_product(matrix.rows, options.max_iterations, basis_required)
        || !checked_product(options.max_iterations, options.max_iterations, square_required)
        || basis_required > kMaxLanczosBasisElements)
        return Status::invalid_argument;
    if (workspace.basis == nullptr || workspace.basis_capacity < basis_required
        || workspace.work == nullptr || workspace.work_capacity < matrix.rows
        || workspace.alpha == nullptr || workspace.alpha_capacity < options.max_iterations
        || workspace.beta == nullptr || workspace.beta_capacity < options.max_iterations
        || workspace.tridiagonal == nullptr
        || workspace.tridiagonal_capacity < square_required
        || workspace.eigenvectors == nullptr
        || workspace.eigenvectors_capacity < square_required)
        return Status::size_mismatch;

    // All caller-owned buffers must be disjoint. This prevents aliasing from
    // corrupting the Krylov basis or the matrix during a supposedly read-only solve.
    auto overlaps = [](const void* a, std::size_t ac, const void* b, std::size_t bc) noexcept {
        if (ac == 0 || bc == 0) return false;
        if (a == nullptr || b == nullptr) return true;
        const auto ab = reinterpret_cast<std::uintptr_t>(a);
        const auto bb = reinterpret_cast<std::uintptr_t>(b);
        if (ac > std::numeric_limits<std::uintptr_t>::max() - ab
            || bc > std::numeric_limits<std::uintptr_t>::max() - bb) return true;
        return ab < bb + bc && bb < ab + ac;
    };
    const std::size_t vec_bytes = matrix.rows * sizeof(double);
    const std::size_t basis_bytes = basis_required * sizeof(double);
    const std::size_t square_bytes = square_required * sizeof(double);
    const std::array<const void*, 9> pointers{{
        eigenvector, workspace.basis, workspace.work, workspace.alpha, workspace.beta,
        workspace.tridiagonal, workspace.eigenvectors, matrix.row_offsets,
        matrix.column_indices
    }};
    const std::array<std::size_t, 9> byte_counts{{
        vec_bytes, basis_bytes, vec_bytes, options.max_iterations * sizeof(double),
        options.max_iterations * sizeof(double), square_bytes, square_bytes,
        (matrix.rows + 1) * sizeof(std::size_t),
        matrix.nonzeros * sizeof(std::uint32_t)
    }};
    for (std::size_t i = 0; i < pointers.size(); ++i) {
        for (std::size_t j = i + 1; j < pointers.size(); ++j) {
            if (overlaps(pointers[i], byte_counts[i], pointers[j], byte_counts[j]))
                return Status::invalid_argument;
        }
        if (overlaps(pointers[i], byte_counts[i], matrix.values,
                     matrix.nonzeros * sizeof(double)))
            return Status::invalid_argument;
    }
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    static_assert(kMaxLanczosIterations == 128 && kMaxLanczosBasisElements == (1U << 22),
                  "Rust Lanczos workspace bounds must match");
    const OhCoreLanczosBuffers buffers{
        workspace.basis, workspace.work, workspace.alpha, workspace.beta,
        workspace.tridiagonal, workspace.eigenvectors, eigenvector
    };
    const auto outcome = overhauled_core_lanczos_v1(buffers, matrix.rows,
        options.max_iterations, options.tolerance, options.seed,
        &matrix, oh_lanczos_dot, oh_lanczos_spmv);
    if (outcome.status != static_cast<std::uint8_t>(Status::ok))
        return static_cast<Status>(outcome.status);
    result.eigenvalue = outcome.eigenvalue;
    result.residual_norm = outcome.residual_norm;
    result.iterations = outcome.iterations;
    result.converged = outcome.converged;
    return Status::ok;
#else
    // Deterministic nonzero starting vector, normalized with a scaled norm.
    std::uint64_t random_state = options.seed;
    double* q = workspace.basis;
    for (std::size_t i = 0; i < matrix.rows; ++i) {
        const auto bits = next_random(random_state);
        q[i] = static_cast<double>((bits >> 11U) & ((1ULL << 53U) - 1ULL))
             / 4503599627370496.0 - 1.0;
    }
    double q_norm = stable_norm(q, matrix.rows);
    if (!(q_norm > 0.0) || !std::isfinite(q_norm)) return Status::numeric_overflow;
    for (std::size_t i = 0; i < matrix.rows; ++i) q[i] /= q_norm;

    std::size_t used = 0;
    double tail_beta = 0.0;
    for (std::size_t iteration = 0; iteration < options.max_iterations; ++iteration) {
        q = workspace.basis + iteration * matrix.rows;
        const Status spmv_status = csr_spmv(matrix, q, matrix.rows,
                                            workspace.work, matrix.rows);
        if (spmv_status != Status::ok) return spmv_status;
        const double alpha = stable_dot(q, workspace.work, matrix.rows);
        if (!std::isfinite(alpha)) return Status::numeric_overflow;
        workspace.alpha[iteration] = alpha;
        for (std::size_t i = 0; i < matrix.rows; ++i)
            workspace.work[i] -= alpha * q[i];
        if (iteration != 0) {
            const double* previous = workspace.basis + (iteration - 1) * matrix.rows;
            for (std::size_t i = 0; i < matrix.rows; ++i)
                workspace.work[i] -= workspace.beta[iteration - 1] * previous[i];
        }

        // Two-pass full modified Gram-Schmidt reorthogonalization.
        for (unsigned pass = 0; pass < 2; ++pass) {
            for (std::size_t basis_index = 0; basis_index <= iteration; ++basis_index) {
                const double* basis_vector = workspace.basis + basis_index * matrix.rows;
                const double projection = stable_dot(basis_vector, workspace.work, matrix.rows);
                if (!std::isfinite(projection)) return Status::numeric_overflow;
                for (std::size_t i = 0; i < matrix.rows; ++i)
                    workspace.work[i] -= projection * basis_vector[i];
            }
        }

        tail_beta = stable_norm(workspace.work, matrix.rows);
        if (!std::isfinite(tail_beta)) return Status::numeric_overflow;
        workspace.beta[iteration] = tail_beta;
        used = iteration + 1;
        const double breakdown_limit = 64.0 * std::numeric_limits<double>::epsilon()
            * std::max(1.0, std::fabs(alpha));
        if (tail_beta <= breakdown_limit || iteration + 1 == options.max_iterations)
            break;
        double* next = workspace.basis + (iteration + 1) * matrix.rows;
        for (std::size_t i = 0; i < matrix.rows; ++i)
            next[i] = workspace.work[i] / tail_beta;
    }

    const std::size_t m = used;
    const std::size_t square = options.max_iterations * options.max_iterations;
    std::fill(workspace.tridiagonal, workspace.tridiagonal + square, 0.0);
    for (std::size_t i = 0; i < m; ++i) {
        workspace.tridiagonal[i * m + i] = workspace.alpha[i];
        if (i + 1 < m) {
            workspace.tridiagonal[i * m + i + 1] = workspace.beta[i];
            workspace.tridiagonal[(i + 1) * m + i] = workspace.beta[i];
        }
    }

    double ritz_value = 0.0;
    std::size_t largest_index = 0;
    if (!jacobi_largest(workspace.tridiagonal, workspace.eigenvectors, m,
                        ritz_value, largest_index))
        return Status::numeric_overflow;

    std::fill(eigenvector, eigenvector + matrix.rows, 0.0);
    for (std::size_t basis_index = 0; basis_index < m; ++basis_index) {
        const double coefficient = workspace.eigenvectors[basis_index * m + largest_index];
        const double* basis_vector = workspace.basis + basis_index * matrix.rows;
        for (std::size_t i = 0; i < matrix.rows; ++i)
            eigenvector[i] += coefficient * basis_vector[i];
    }
    const double result_norm = stable_norm(eigenvector, matrix.rows);
    if (!(result_norm > 0.0) || !std::isfinite(result_norm))
        return Status::numeric_overflow;
    for (std::size_t i = 0; i < matrix.rows; ++i) eigenvector[i] /= result_norm;

    result.eigenvalue = ritz_value;
    result.residual_norm = tail_beta
        * std::fabs(workspace.eigenvectors[(m - 1) * m + largest_index]);
    result.iterations = used;
    result.converged = result.residual_norm
        <= options.tolerance * std::max(1.0, std::fabs(ritz_value));
    return Status::ok;
#endif
}

} // namespace nvlink::math_fabric::sparse
