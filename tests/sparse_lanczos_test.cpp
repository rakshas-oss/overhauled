// SPDX-License-Identifier: MIT
#include "sparse_lanczos.h"

#include <array>
#include <cassert>
#include <cmath>

using namespace nvlink::math_fabric::sparse;

int main() {
    // A = [2 -1 0; -1 2 -1; 0 -1 2], lambda_max = 2 + sqrt(2).
    const std::array<std::size_t, 4> offsets{{0, 2, 5, 7}};
    const std::array<std::uint32_t, 7> columns{{0, 1, 0, 1, 2, 1, 2}};
    const std::array<double, 7> values{{2, -1, -1, 2, -1, -1, 2}};
    const CsrMatrixView matrix{offsets.data(), columns.data(), values.data(), 3, 3, 7};

    constexpr std::size_t kIterations = 8;
    std::array<double, 3 * kIterations> basis{};
    std::array<double, 3> work{};
    std::array<double, kIterations> alpha{};
    std::array<double, kIterations> beta{};
    std::array<double, kIterations * kIterations> tridiagonal{};
    std::array<double, kIterations * kIterations> eigenvectors{};
    std::array<double, 3> eigenvector{};
    LanczosWorkspace workspace{basis.data(), basis.size(), work.data(), work.size(),
        alpha.data(), alpha.size(), beta.data(), beta.size(), tridiagonal.data(),
        tridiagonal.size(), eigenvectors.data(), eigenvectors.size()};
    LanczosOptions options;
    options.max_iterations = kIterations;
    options.tolerance = 1.0e-10;
    options.seed = 0x123456789abcdefULL;

    LanczosResult result;
    assert(lanczos_largest_eigenpair(matrix, options, workspace, eigenvector.data(),
        eigenvector.size(), result) == Status::ok);
    assert(result.converged);
    assert(result.iterations <= 3);
    assert(std::fabs(result.eigenvalue - (2.0 + std::sqrt(2.0))) < 1.0e-9);
    assert(result.residual_norm < 1.0e-9);

    // Verify the returned vector directly against A*x = lambda*x.
    std::array<double, 3> product{};
    assert(csr_spmv(matrix, eigenvector.data(), eigenvector.size(),
                    product.data(), product.size()) == Status::ok);
    for (std::size_t i = 0; i < 3; ++i)
        assert(std::fabs(product[i] - result.eigenvalue * eigenvector[i]) < 1.0e-8);

    // Identical seed produces identical eigenpair and iteration count.
    std::array<double, 3 * kIterations> basis_again{};
    std::array<double, 3> work_again{};
    std::array<double, kIterations> alpha_again{};
    std::array<double, kIterations> beta_again{};
    std::array<double, kIterations * kIterations> tri_again{};
    std::array<double, kIterations * kIterations> vectors_again{};
    std::array<double, 3> eigenvector_again{};
    LanczosWorkspace workspace_again{basis_again.data(), basis_again.size(),
        work_again.data(), work_again.size(), alpha_again.data(), alpha_again.size(),
        beta_again.data(), beta_again.size(), tri_again.data(), tri_again.size(),
        vectors_again.data(), vectors_again.size()};
    LanczosResult result_again;
    assert(lanczos_largest_eigenpair(matrix, options, workspace_again,
        eigenvector_again.data(), eigenvector_again.size(), result_again) == Status::ok);
    assert(result_again.iterations == result.iterations);
    assert(result_again.eigenvalue == result.eigenvalue);
    assert(eigenvector_again == eigenvector);

    // Workspace bounds and aliasing are rejected before output is modified.
    LanczosWorkspace undersized = workspace;
    undersized.basis_capacity = 1;
    eigenvector.fill(17.0);
    assert(lanczos_largest_eigenpair(matrix, options, undersized, eigenvector.data(),
        eigenvector.size(), result) == Status::size_mismatch);
    assert((eigenvector == std::array<double, 3>{{17.0, 17.0, 17.0}}));
    LanczosWorkspace aliased = workspace;
    aliased.work = aliased.basis;
    aliased.work_capacity = aliased.basis_capacity;
    assert(lanczos_largest_eigenpair(matrix, LanczosOptions{}, aliased,
        eigenvector.data(), eigenvector.size(), result) == Status::invalid_argument);
    assert((eigenvector == std::array<double, 3>{{17.0, 17.0, 17.0}}));

    options.max_iterations = kMaxLanczosIterations + 1;
    assert(lanczos_largest_eigenpair(matrix, options, workspace, eigenvector.data(),
        eigenvector.size(), result) == Status::invalid_argument);
    return 0;
}
