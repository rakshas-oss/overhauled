// SPDX-License-Identifier: MIT
#include "sparse_lanczos_cuda.h"

#include <cuda_runtime.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>

namespace nvlink::math_fabric::sparse {
namespace {

struct DeviceBuffer {
    void* pointer{nullptr};
    ~DeviceBuffer() { if (pointer != nullptr) (void)cudaFree(pointer); }
    bool allocate(std::size_t bytes) noexcept {
        return bytes == 0 || cudaMalloc(&pointer, bytes) == cudaSuccess;
    }
};

bool checked_product(std::size_t a, std::size_t b, std::size_t& out) noexcept {
    if (a != 0 && b > std::numeric_limits<std::size_t>::max() / a) return false;
    out = a * b;
    return true;
}

bool add_bounded(std::size_t part, std::size_t limit, std::size_t& total) noexcept {
    if (total > limit || part > limit - total) return false;
    total += part;
    return true;
}

bool overlaps(const void* left, std::size_t left_bytes,
              const void* right, std::size_t right_bytes) noexcept {
    if (left_bytes == 0 || right_bytes == 0) return false;
    const auto l = reinterpret_cast<std::uintptr_t>(left);
    const auto r = reinterpret_cast<std::uintptr_t>(right);
    if (left == nullptr || right == nullptr
        || left_bytes > std::numeric_limits<std::uintptr_t>::max() - l
        || right_bytes > std::numeric_limits<std::uintptr_t>::max() - r)
        return true;
    return l < r + right_bytes && r < l + left_bytes;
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
        double diagonal_scale = 1.0;
        double largest_off_diagonal = 0.0;
        for (std::size_t p = 0; p < n; ++p) {
            diagonal_scale = std::max(diagonal_scale, std::fabs(matrix[p * n + p]));
            for (std::size_t q = p + 1; q < n; ++q)
                largest_off_diagonal = std::max(largest_off_diagonal,
                                                std::fabs(matrix[p * n + q]));
        }
        if (largest_off_diagonal <= 8.0 * std::numeric_limits<double>::epsilon()
                                      * diagonal_scale) break;
        for (std::size_t p = 0; p < n; ++p) {
            for (std::size_t q = p + 1; q < n; ++q) {
                const double apq = matrix[p * n + q];
                if (std::fabs(apq) <= 4.0 * std::numeric_limits<double>::epsilon()
                                      * diagonal_scale) continue;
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

__global__ void spmv_kernel(const std::size_t* offsets,
                            const std::uint32_t* columns,
                            const double* values, const double* x,
                            double* y, std::size_t rows) {
    const std::size_t row = static_cast<std::size_t>(blockIdx.x) * blockDim.x
                          + threadIdx.x;
    if (row >= rows) return;
    double sum = 0.0;
    for (std::size_t j = offsets[row]; j < offsets[row + 1]; ++j)
        sum += values[j] * x[columns[j]];
    y[row] = sum;
}

// The scalar reductions are deliberately deterministic. Vector updates and
// sparse products are parallel; reduction optimization is deferred to the
// measured-kernel milestone rather than introducing nondeterministic atomics.
__global__ void dot_kernel(const double* a, const double* b,
                           std::size_t n, double* result) {
    if (blockIdx.x != 0 || threadIdx.x != 0) return;
    double sum = 0.0;
    for (std::size_t i = 0; i < n; ++i) sum += a[i] * b[i];
    *result = sum;
}

__global__ void norm_kernel(const double* x, std::size_t n, double* result) {
    if (blockIdx.x != 0 || threadIdx.x != 0) return;
    double scale = 0.0;
    double sum = 1.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double value = fabs(x[i]);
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
    *result = scale == 0.0 ? 0.0 : scale * sqrt(sum);
}

__global__ void axpy_kernel(double* y, const double* x, double factor,
                            std::size_t n) {
    const std::size_t i = static_cast<std::size_t>(blockIdx.x) * blockDim.x
                        + threadIdx.x;
    if (i < n) y[i] += factor * x[i];
}

__global__ void scale_copy_kernel(double* destination, const double* source,
                                  double scale, std::size_t n) {
    const std::size_t i = static_cast<std::size_t>(blockIdx.x) * blockDim.x
                        + threadIdx.x;
    if (i < n) destination[i] = source[i] * scale;
}

__global__ void combine_basis_kernel(const double* basis, const double* coefficients,
                                     double* output, std::size_t rows,
                                     std::size_t used) {
    const std::size_t row = static_cast<std::size_t>(blockIdx.x) * blockDim.x
                          + threadIdx.x;
    if (row >= rows) return;
    double sum = 0.0;
    for (std::size_t j = 0; j < used; ++j)
        sum += coefficients[j] * basis[j * rows + row];
    output[row] = sum;
}

bool launch_ok() noexcept {
    return cudaGetLastError() == cudaSuccess;
}

bool copy_scalar(double* host, const double* device) noexcept {
    return cudaMemcpy(host, device, sizeof(double), cudaMemcpyDeviceToHost) == cudaSuccess;
}

} // namespace

CudaStatus cuda_lanczos_largest_eigenpair(
    CsrMatrixView matrix, const CudaLanczosOptions& options,
    double* eigenvector, std::size_t eigenvector_size,
    LanczosResult& result) noexcept {
    result = {};
    const auto& lanczos = options.lanczos;
    if (validate_csr(matrix, true) != Status::ok)
        return CudaStatus::invalid_structure;
    if (eigenvector == nullptr || eigenvector_size != matrix.rows
        || lanczos.max_iterations == 0
        || lanczos.max_iterations > kMaxLanczosIterations
        || !std::isfinite(lanczos.tolerance) || lanczos.tolerance <= 0.0
        || lanczos.tolerance >= 1.0 || lanczos.seed == 0
        || options.max_device_bytes == 0
        || options.max_device_bytes > kMaxCudaLanczosDeviceBytes)
        return CudaStatus::invalid_argument;

    std::size_t basis_elements = 0, basis_bytes = 0, offsets_bytes = 0;
    std::size_t columns_bytes = 0, values_bytes = 0, vector_bytes = 0;
    std::size_t scalar_bytes = 0, coefficient_bytes = 0, total_bytes = 0;
    if (!checked_product(matrix.rows, lanczos.max_iterations, basis_elements)
        || basis_elements > kMaxLanczosBasisElements
        || !checked_product(basis_elements, sizeof(double), basis_bytes)
        || !checked_product(matrix.rows + 1, sizeof(std::size_t), offsets_bytes)
        || !checked_product(matrix.nonzeros, sizeof(std::uint32_t), columns_bytes)
        || !checked_product(matrix.nonzeros, sizeof(double), values_bytes)
        || !checked_product(matrix.rows, sizeof(double), vector_bytes)
        || !checked_product(lanczos.max_iterations, sizeof(double), scalar_bytes)
        || !checked_product(lanczos.max_iterations, sizeof(double), coefficient_bytes))
        return CudaStatus::resource_limit;

    if (overlaps(eigenvector, vector_bytes, matrix.row_offsets, offsets_bytes)
        || overlaps(eigenvector, vector_bytes, matrix.column_indices, columns_bytes)
        || overlaps(eigenvector, vector_bytes, matrix.values, values_bytes))
        return CudaStatus::invalid_argument;

    const std::size_t parts[] = {basis_bytes, offsets_bytes, columns_bytes,
        values_bytes, vector_bytes, scalar_bytes, scalar_bytes,
        coefficient_bytes, vector_bytes, sizeof(double)};
    for (const auto part : parts)
        if (!add_bounded(part, options.max_device_bytes, total_bytes))
            return CudaStatus::resource_limit;

    if (!cuda_spmv_available()) return CudaStatus::unavailable;

    std::unique_ptr<double[]> initial(new (std::nothrow) double[matrix.rows]);
    if (!initial) return CudaStatus::resource_limit;
    std::uint64_t random_state = lanczos.seed;
    double initial_norm = 0.0;
    for (std::size_t i = 0; i < matrix.rows; ++i) {
        const auto bits = next_random(random_state);
        initial[i] = static_cast<double>((bits >> 11U) & ((1ULL << 53U) - 1ULL))
                   / 4503599627370496.0 - 1.0;
        initial_norm = std::hypot(initial_norm, initial[i]);
    }
    if (!(initial_norm > 0.0) || !std::isfinite(initial_norm))
        return CudaStatus::numeric_overflow;
    for (std::size_t i = 0; i < matrix.rows; ++i) initial[i] /= initial_norm;

    DeviceBuffer d_offsets, d_columns, d_values, d_basis, d_work;
    DeviceBuffer d_alpha, d_beta, d_scalar, d_coefficients, d_output;
    if (!d_offsets.allocate(offsets_bytes) || !d_columns.allocate(columns_bytes)
        || !d_values.allocate(values_bytes) || !d_basis.allocate(basis_bytes)
        || !d_work.allocate(vector_bytes) || !d_alpha.allocate(scalar_bytes)
        || !d_beta.allocate(scalar_bytes) || !d_scalar.allocate(sizeof(double))
        || !d_coefficients.allocate(coefficient_bytes)
        || !d_output.allocate(vector_bytes))
        return CudaStatus::runtime_error;

    if (cudaMemcpy(d_offsets.pointer, matrix.row_offsets, offsets_bytes,
                   cudaMemcpyHostToDevice) != cudaSuccess
        || (columns_bytes != 0 && cudaMemcpy(d_columns.pointer, matrix.column_indices,
                   columns_bytes, cudaMemcpyHostToDevice) != cudaSuccess)
        || (values_bytes != 0 && cudaMemcpy(d_values.pointer, matrix.values,
                   values_bytes, cudaMemcpyHostToDevice) != cudaSuccess)
        || cudaMemcpy(d_basis.pointer, initial.get(), vector_bytes,
                   cudaMemcpyHostToDevice) != cudaSuccess)
        return CudaStatus::runtime_error;

    auto* basis = static_cast<double*>(d_basis.pointer);
    auto* work = static_cast<double*>(d_work.pointer);
    auto* alpha = static_cast<double*>(d_alpha.pointer);
    auto* beta = static_cast<double*>(d_beta.pointer);
    auto* scalar = static_cast<double*>(d_scalar.pointer);
    constexpr unsigned int threads = 256;
    const unsigned int blocks = static_cast<unsigned int>(
        (matrix.rows + threads - 1) / threads);
    std::size_t used = 0;
    double tail_beta = 0.0;

    for (std::size_t iteration = 0; iteration < lanczos.max_iterations; ++iteration) {
        double* q = basis + iteration * matrix.rows;
        spmv_kernel<<<blocks, threads>>>(
            static_cast<const std::size_t*>(d_offsets.pointer),
            static_cast<const std::uint32_t*>(d_columns.pointer),
            static_cast<const double*>(d_values.pointer), q, work, matrix.rows);
        if (!launch_ok()) return CudaStatus::runtime_error;

        dot_kernel<<<1, 1>>>(q, work, matrix.rows, alpha + iteration);
        if (!launch_ok() || !copy_scalar(&tail_beta, alpha + iteration))
            return CudaStatus::runtime_error;
        if (!std::isfinite(tail_beta)) return CudaStatus::numeric_overflow;
        const double current_alpha = tail_beta;
        axpy_kernel<<<blocks, threads>>>(work, q, -current_alpha, matrix.rows);
        if (!launch_ok()) return CudaStatus::runtime_error;

        if (iteration != 0) {
            const double* previous = basis + (iteration - 1) * matrix.rows;
            double previous_beta = 0.0;
            if (!copy_scalar(&previous_beta, beta + iteration - 1))
                return CudaStatus::runtime_error;
            axpy_kernel<<<blocks, threads>>>(work, previous, -previous_beta, matrix.rows);
            if (!launch_ok()) return CudaStatus::runtime_error;
        }

        for (unsigned int pass = 0; pass < 2; ++pass) {
            for (std::size_t j = 0; j <= iteration; ++j) {
                const double* qj = basis + j * matrix.rows;
                dot_kernel<<<1, 1>>>(qj, work, matrix.rows, scalar);
                double projection = 0.0;
                if (!launch_ok() || !copy_scalar(&projection, scalar))
                    return CudaStatus::runtime_error;
                if (!std::isfinite(projection)) return CudaStatus::numeric_overflow;
                axpy_kernel<<<blocks, threads>>>(work, qj, -projection, matrix.rows);
                if (!launch_ok()) return CudaStatus::runtime_error;
            }
        }

        norm_kernel<<<1, 1>>>(work, matrix.rows, beta + iteration);
        if (!launch_ok() || !copy_scalar(&tail_beta, beta + iteration))
            return CudaStatus::runtime_error;
        if (!std::isfinite(tail_beta)) return CudaStatus::numeric_overflow;
        used = iteration + 1;
        const double breakdown_limit = 64.0 * std::numeric_limits<double>::epsilon()
            * std::max(1.0, std::fabs(current_alpha));
        if (tail_beta <= breakdown_limit || iteration + 1 == lanczos.max_iterations)
            break;
        scale_copy_kernel<<<blocks, threads>>>(
            basis + (iteration + 1) * matrix.rows, work, 1.0 / tail_beta, matrix.rows);
        if (!launch_ok()) return CudaStatus::runtime_error;
    }

    std::array<double, kMaxLanczosIterations> host_alpha{};
    std::array<double, kMaxLanczosIterations> host_beta{};
    if (cudaMemcpy(host_alpha.data(), d_alpha.pointer, used * sizeof(double),
                   cudaMemcpyDeviceToHost) != cudaSuccess
        || cudaMemcpy(host_beta.data(), d_beta.pointer, used * sizeof(double),
                   cudaMemcpyDeviceToHost) != cudaSuccess)
        return CudaStatus::runtime_error;

    std::array<double, kMaxLanczosIterations * kMaxLanczosIterations> projected{};
    std::array<double, kMaxLanczosIterations * kMaxLanczosIterations> projected_vectors{};
    for (std::size_t i = 0; i < used; ++i) {
        projected[i * used + i] = host_alpha[i];
        if (i + 1 < used) {
            projected[i * used + i + 1] = host_beta[i];
            projected[(i + 1) * used + i] = host_beta[i];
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
    if (cudaMemcpy(d_coefficients.pointer, coefficients.data(),
                   used * sizeof(double), cudaMemcpyHostToDevice) != cudaSuccess)
        return CudaStatus::runtime_error;
    combine_basis_kernel<<<blocks, threads>>>(basis,
        static_cast<const double*>(d_coefficients.pointer),
        static_cast<double*>(d_output.pointer), matrix.rows, used);
    if (!launch_ok()) return CudaStatus::runtime_error;
    norm_kernel<<<1, 1>>>(static_cast<const double*>(d_output.pointer),
                          matrix.rows, scalar);
    double result_norm = 0.0;
    if (!launch_ok() || !copy_scalar(&result_norm, scalar))
        return CudaStatus::runtime_error;
    if (!(result_norm > 0.0) || !std::isfinite(result_norm))
        return CudaStatus::numeric_overflow;
    scale_copy_kernel<<<blocks, threads>>>(static_cast<double*>(d_output.pointer),
        static_cast<const double*>(d_output.pointer), 1.0 / result_norm, matrix.rows);
    if (!launch_ok()) return CudaStatus::runtime_error;

    std::unique_ptr<double[]> staged(new (std::nothrow) double[matrix.rows]);
    if (!staged) return CudaStatus::resource_limit;
    if (cudaMemcpy(staged.get(), d_output.pointer, vector_bytes,
                   cudaMemcpyDeviceToHost) != cudaSuccess)
        return CudaStatus::runtime_error;
    for (std::size_t i = 0; i < matrix.rows; ++i)
        if (!std::isfinite(staged[i])) return CudaStatus::numeric_overflow;

    const double residual = tail_beta * std::fabs(coefficients[used - 1]);
    if (!std::isfinite(residual)) return CudaStatus::numeric_overflow;
    std::copy(staged.get(), staged.get() + matrix.rows, eigenvector);
    result.eigenvalue = eigenvalue;
    result.residual_norm = residual;
    result.iterations = used;
    result.converged = residual
        <= lanczos.tolerance * std::max(1.0, std::fabs(eigenvalue));
    return CudaStatus::ok;
}

} // namespace nvlink::math_fabric::sparse
