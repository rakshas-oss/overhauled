// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>

namespace nvlink::math_fabric::sparse {
namespace {

bool product(std::size_t a, std::size_t b, std::size_t& out) noexcept {
    if (a && b > std::numeric_limits<std::size_t>::max() / a) return false;
    out = a * b;
    return true;
}

bool overlaps(const void* a, std::size_t as,
              const void* b, std::size_t bs) noexcept {
    if (!as || !bs) return false;
    const auto ap = reinterpret_cast<std::uintptr_t>(a);
    const auto bp = reinterpret_cast<std::uintptr_t>(b);
    if (!a || !b || as > std::numeric_limits<std::uintptr_t>::max() - ap
        || bs > std::numeric_limits<std::uintptr_t>::max() - bp) return true;
    return ap < bp + bs && bp < ap + as;
}

std::uint64_t next_random(std::uint64_t& state) noexcept {
    state ^= state >> 12U;
    state ^= state << 25U;
    state ^= state >> 27U;
    return state * 2685821657736338717ULL;
}

double stable_norm(const double* values, std::size_t count) noexcept {
    double norm = 0.0;
    for (std::size_t i = 0; i < count; ++i)
        norm = std::hypot(norm, values[i]);
    return norm;
}

bool jacobi_largest(double* matrix, double* vectors, std::size_t n,
                    double& eigenvalue, std::size_t& largest_index) noexcept {
    for (std::size_t row = 0; row < n; ++row)
        for (std::size_t column = 0; column < n; ++column)
            vectors[row * n + column] = row == column ? 1.0 : 0.0;

    for (std::size_t sweep = 0; sweep < 32; ++sweep) {
        double scale = 1.0;
        double largest = 0.0;
        for (std::size_t p = 0; p < n; ++p) {
            scale = std::max(scale, std::fabs(matrix[p * n + p]));
            for (std::size_t q = p + 1; q < n; ++q)
                largest = std::max(largest, std::fabs(matrix[p * n + q]));
        }
        if (largest <= 8.0 * std::numeric_limits<double>::epsilon() * scale)
            break;
        for (std::size_t p = 0; p < n; ++p) {
            for (std::size_t q = p + 1; q < n; ++q) {
                const double apq = matrix[p * n + q];
                if (std::fabs(apq) <= 4.0 * std::numeric_limits<double>::epsilon()
                                      * scale) continue;
                const double app = matrix[p * n + p];
                const double aqq = matrix[q * n + q];
                const double tau = (aqq - app) / (2.0 * apq);
                const double t = (tau >= 0.0 ? 1.0 : -1.0)
                    / (std::fabs(tau) + std::sqrt(1.0 + tau * tau));
                const double c = 1.0 / std::sqrt(1.0 + t * t);
                const double s = t * c;
                matrix[p * n + p] = app - t * apq;
                matrix[q * n + q] = aqq + t * apq;
                matrix[p * n + q] = matrix[q * n + p] = 0.0;
                for (std::size_t k = 0; k < n; ++k) {
                    if (k == p || k == q) continue;
                    const double akp = matrix[k * n + p];
                    const double akq = matrix[k * n + q];
                    matrix[k * n + p] = matrix[p * n + k] = c * akp - s * akq;
                    matrix[k * n + q] = matrix[q * n + k] = s * akp + c * akq;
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

struct SessionGuard {
    MultiGpuSpmvSession* session{nullptr};
    CudaStatus destroy() noexcept {
        if (!session) return CudaStatus::ok;
        const auto status = cuda_lanczos_multi_spmv_session_destroy(&session);
        return status;
    }
    ~SessionGuard() { if (session) (void)cuda_lanczos_multi_spmv_session_destroy(&session); }
};

} // namespace

CudaStatus cuda_lanczos_multi_largest_eigenpair(
    CsrMatrixView matrix, const CudaLanczosDeviceTopology& topology,
    const MultiGpuLanczosOptions& options,
    double* eigenvector, std::size_t eigenvector_size,
    LanczosResult& result, const std::atomic_bool* cancellation) noexcept {
    const auto& lanczos = options.lanczos;
    if (validate_csr(matrix, true) != Status::ok)
        return CudaStatus::invalid_structure;
    if (!eigenvector || eigenvector_size != matrix.rows
        || lanczos.max_iterations == 0
        || lanczos.max_iterations > kMaxLanczosIterations
        || !std::isfinite(lanczos.tolerance) || lanczos.tolerance <= 0.0
        || lanczos.tolerance >= 1.0 || lanczos.seed == 0
        || options.max_device_bytes == 0
        || options.max_device_bytes > kMaxMultiGpuLanczosDeviceBytes
        || options.max_total_device_bytes == 0)
        return CudaStatus::invalid_argument;
    if (topology.device_count < 2
        || topology.device_count > kMaxCudaLanczosDevices)
        return CudaStatus::invalid_argument;
    if (cancellation && cancellation->load(std::memory_order_relaxed))
        return CudaStatus::cancelled;

    std::size_t basis_elements = 0, vector_bytes = 0, offsets_bytes = 0;
    std::size_t columns_bytes = 0, values_bytes = 0;
    if (!product(matrix.rows, lanczos.max_iterations, basis_elements)
        || basis_elements > kMaxLanczosBasisElements
        || !product(matrix.rows, sizeof(double), vector_bytes)
        || !product(matrix.rows + 1, sizeof(std::size_t), offsets_bytes)
        || !product(matrix.nonzeros, sizeof(std::uint32_t), columns_bytes)
        || !product(matrix.nonzeros, sizeof(double), values_bytes))
        return CudaStatus::resource_limit;
    if (overlaps(eigenvector, vector_bytes, matrix.row_offsets, offsets_bytes)
        || overlaps(eigenvector, vector_bytes, matrix.column_indices, columns_bytes)
        || overlaps(eigenvector, vector_bytes, matrix.values, values_bytes))
        return CudaStatus::invalid_argument;

    std::unique_ptr<double[]> basis(new (std::nothrow) double[basis_elements]);
    std::unique_ptr<double[]> work(new (std::nothrow) double[matrix.rows]);
    std::unique_ptr<double[]> staged_vector(new (std::nothrow) double[matrix.rows]);
    if (!basis || !work || !staged_vector) return CudaStatus::resource_limit;

    SessionGuard session;
    const auto created = cuda_lanczos_multi_spmv_session_create(
        matrix, topology, options.max_device_bytes,
        options.max_total_device_bytes, &session.session);
    if (created != CudaStatus::ok) return created;

    std::uint64_t random_state = lanczos.seed;
    double initial_norm = 0.0;
    for (std::size_t i = 0; i < matrix.rows; ++i) {
        const auto bits = next_random(random_state);
        basis[i] = static_cast<double>((bits >> 11U) & ((1ULL << 53U) - 1ULL))
                 / 4503599627370496.0 - 1.0;
        initial_norm = std::hypot(initial_norm, basis[i]);
    }
    if (!(initial_norm > 0.0) || !std::isfinite(initial_norm))
        return CudaStatus::numeric_overflow;
    for (std::size_t i = 0; i < matrix.rows; ++i) basis[i] /= initial_norm;

    std::array<double, kMaxLanczosIterations> alpha{};
    std::array<double, kMaxLanczosIterations> beta{};
    std::size_t used = 0;
    double tail_beta = 0.0;

    for (std::size_t iteration = 0; iteration < lanczos.max_iterations; ++iteration) {
        if (cancellation && cancellation->load(std::memory_order_relaxed))
            return CudaStatus::cancelled;
        const double* q = basis.get() + iteration * matrix.rows;
        const auto applied = cuda_lanczos_multi_spmv_session_apply(
            session.session, q, matrix.rows, work.get(), matrix.rows, cancellation);
        if (applied != CudaStatus::ok) return applied;

        double dot = 0.0;
        for (std::size_t i = 0; i < matrix.rows; ++i) dot += q[i] * work[i];
        if (!std::isfinite(dot)) return CudaStatus::numeric_overflow;
        alpha[iteration] = dot;
        for (std::size_t i = 0; i < matrix.rows; ++i)
            work[i] -= dot * q[i];
        if (iteration != 0) {
            const double* previous = basis.get() + (iteration - 1) * matrix.rows;
            for (std::size_t i = 0; i < matrix.rows; ++i)
                work[i] -= beta[iteration - 1] * previous[i];
        }

        // Deterministic two-pass full reorthogonalization. The reduction order
        // is fixed on the host; no floating-point atomics are used.
        for (unsigned pass = 0; pass < 2; ++pass) {
            for (std::size_t j = 0; j <= iteration; ++j) {
                if (cancellation && cancellation->load(std::memory_order_relaxed))
                    return CudaStatus::cancelled;
                const double* qj = basis.get() + j * matrix.rows;
                double projection = 0.0;
                for (std::size_t i = 0; i < matrix.rows; ++i)
                    projection += qj[i] * work[i];
                if (!std::isfinite(projection)) return CudaStatus::numeric_overflow;
                for (std::size_t i = 0; i < matrix.rows; ++i)
                    work[i] -= projection * qj[i];
            }
        }

        tail_beta = stable_norm(work.get(), matrix.rows);
        if (!std::isfinite(tail_beta)) return CudaStatus::numeric_overflow;
        beta[iteration] = tail_beta;
        used = iteration + 1;
        const double breakdown_limit = 64.0 * std::numeric_limits<double>::epsilon()
            * std::max(1.0, std::fabs(alpha[iteration]));
        if (tail_beta <= breakdown_limit || iteration + 1 == lanczos.max_iterations)
            break;
        double* next = basis.get() + (iteration + 1) * matrix.rows;
        for (std::size_t i = 0; i < matrix.rows; ++i)
            next[i] = work[i] / tail_beta;
    }

    std::array<double, kMaxLanczosIterations * kMaxLanczosIterations> projected{};
    std::array<double, kMaxLanczosIterations * kMaxLanczosIterations> projected_vectors{};
    for (std::size_t i = 0; i < used; ++i) {
        projected[i * used + i] = alpha[i];
        if (i + 1 < used) {
            projected[i * used + i + 1] = beta[i];
            projected[(i + 1) * used + i] = beta[i];
        }
    }
    double eigenvalue = 0.0;
    std::size_t largest_index = 0;
    if (!jacobi_largest(projected.data(), projected_vectors.data(), used,
                        eigenvalue, largest_index))
        return CudaStatus::numeric_overflow;

    std::array<double, kMaxLanczosIterations> coefficients{};
    for (std::size_t i = 0; i < used; ++i)
        coefficients[i] = projected_vectors[i * used + largest_index];
    for (std::size_t row = 0; row < matrix.rows; ++row) {
        double sum = 0.0;
        for (std::size_t j = 0; j < used; ++j)
            sum += coefficients[j] * basis[j * matrix.rows + row];
        staged_vector[row] = sum;
    }
    const double vector_norm = stable_norm(staged_vector.get(), matrix.rows);
    if (!(vector_norm > 0.0) || !std::isfinite(vector_norm))
        return CudaStatus::numeric_overflow;
    for (std::size_t i = 0; i < matrix.rows; ++i) {
        staged_vector[i] /= vector_norm;
        if (!std::isfinite(staged_vector[i])) return CudaStatus::numeric_overflow;
    }
    const double residual = tail_beta * std::fabs(coefficients[used - 1]);
    if (!std::isfinite(residual)) return CudaStatus::numeric_overflow;

    const auto destroyed = session.destroy();
    if (destroyed != CudaStatus::ok) return CudaStatus::runtime_error;

    std::copy(staged_vector.get(), staged_vector.get() + matrix.rows, eigenvector);
    LanczosResult staged_result{};
    staged_result.eigenvalue = eigenvalue;
    staged_result.residual_norm = residual;
    staged_result.iterations = used;
    staged_result.converged = residual
        <= lanczos.tolerance * std::max(1.0, std::fabs(eigenvalue));
    result = staged_result;
    return CudaStatus::ok;
}

} // namespace nvlink::math_fabric::sparse
