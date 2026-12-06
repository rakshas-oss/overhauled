// SPDX-License-Identifier: MIT
// Bounded CPU Lanczos reference for sparse symmetric matrices.
#pragma once

#include "sparse_eigen.h"

namespace nvlink::math_fabric::sparse {

constexpr std::size_t kMaxLanczosIterations = 128;
constexpr std::size_t kMaxLanczosBasisElements = 1U << 22; // 32 MiB of doubles.

struct LanczosOptions {
    std::size_t max_iterations{32};
    double tolerance{1.0e-10};
    std::uint64_t seed{0x9e3779b97f4a7c15ULL};
};

// All storage is caller-owned. basis_capacity is measured in doubles and must
// hold rows * max_iterations. tridiagonal_capacity and eigenvectors_capacity
// must each hold max_iterations * max_iterations doubles.
struct LanczosWorkspace {
    double* basis{nullptr};
    std::size_t basis_capacity{0};
    double* work{nullptr};
    std::size_t work_capacity{0};
    double* alpha{nullptr};
    std::size_t alpha_capacity{0};
    double* beta{nullptr};
    std::size_t beta_capacity{0};
    double* tridiagonal{nullptr};
    std::size_t tridiagonal_capacity{0};
    double* eigenvectors{nullptr};
    std::size_t eigenvectors_capacity{0};
};

struct LanczosResult {
    double eigenvalue{0.0};
    double residual_norm{0.0};
    std::size_t iterations{0};
    bool converged{false};
};

// Computes the largest algebraic eigenpair of a real symmetric CSR matrix.
// Uses deterministic initialization, two-pass full reorthogonalization, and a
// bounded Jacobi solve of the projected tridiagonal matrix. No allocation,
// threads, scheduler calls, or device transfers occur. A non-converged result
// is still returned with its residual estimate; callers decide whether it is
// acceptable for their workload.
Status lanczos_largest_eigenpair(CsrMatrixView matrix,
                                const LanczosOptions& options,
                                LanczosWorkspace workspace,
                                double* eigenvector,
                                std::size_t eigenvector_size,
                                LanczosResult& result) noexcept;

} // namespace nvlink::math_fabric::sparse
