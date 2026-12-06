// SPDX-License-Identifier: MIT
#include "sparse_eigen.h"

#include <array>
#include <cassert>
#include <cmath>
#include <limits>

using nvlink::math_fabric::sparse::CsrMatrixView;
using nvlink::math_fabric::sparse::Status;

int main() {
    // Symmetric tridiagonal matrix: [2 -1 0; -1 2 -1; 0 -1 2].
    const std::array<std::size_t, 4> offsets{{0, 2, 5, 7}};
    const std::array<std::uint32_t, 7> columns{{0, 1, 0, 1, 2, 1, 2}};
    const std::array<double, 7> values{{2, -1, -1, 2, -1, -1, 2}};
    const CsrMatrixView matrix{offsets.data(), columns.data(), values.data(), 3, 3, 7};
    assert(nvlink::math_fabric::sparse::validate_csr(matrix, true) == Status::ok);

    const std::array<double, 3> input{{1, 2, 3}};
    std::array<double, 3> output{{-9, -9, -9}};
    assert(nvlink::math_fabric::sparse::csr_spmv(
        matrix, input.data(), input.size(), output.data(), output.size()) == Status::ok);
    assert((output == std::array<double, 3>{{0, 0, 4}}));

    // Output remains unchanged on invalid input and numerical overflow.
    const std::array<double, 3> non_finite{{1, std::numeric_limits<double>::quiet_NaN(), 3}};
    const auto before = output;
    assert(nvlink::math_fabric::sparse::csr_spmv(
        matrix, non_finite.data(), non_finite.size(), output.data(), output.size())
        == Status::invalid_argument);
    assert(output == before);

    const std::array<std::size_t, 2> one_offset{{0, 1}};
    const std::array<std::uint32_t, 1> one_column{{0}};
    const std::array<double, 1> huge{{std::numeric_limits<double>::max()}};
    const CsrMatrixView huge_matrix{one_offset.data(), one_column.data(), huge.data(), 1, 1, 1};
    const std::array<double, 1> two{{2.0}};
    std::array<double, 1> sentinel{{42.0}};
    assert(nvlink::math_fabric::sparse::csr_spmv(
        huge_matrix, two.data(), 1, sentinel.data(), 1) == Status::numeric_overflow);
    assert(sentinel[0] == 42.0);

    assert(nvlink::math_fabric::sparse::csr_spmv(
        matrix, input.data(), 2, output.data(), output.size()) == Status::size_mismatch);
    assert(nvlink::math_fabric::sparse::csr_spmv(
        matrix, input.data(), input.size(), const_cast<double*>(input.data()), input.size())
        == Status::invalid_argument);

    // Reject non-canonical rows and asymmetric structure/value pairs.
    const std::array<std::uint32_t, 7> unsorted{{1, 0, 0, 1, 2, 1, 2}};
    const CsrMatrixView unsorted_matrix{offsets.data(), unsorted.data(), values.data(), 3, 3, 7};
    assert(nvlink::math_fabric::sparse::validate_csr(unsorted_matrix) == Status::invalid_structure);
    const std::array<double, 7> asymmetric{{2, -1, -2, 2, -1, -1, 2}};
    const CsrMatrixView asymmetric_matrix{offsets.data(), columns.data(), asymmetric.data(), 3, 3, 7};
    assert(nvlink::math_fabric::sparse::validate_csr(asymmetric_matrix, true)
        == Status::invalid_structure);

    // Invalid offsets and non-finite coefficients are rejected.
    const std::array<std::size_t, 4> bad_offsets{{0, 3, 2, 7}};
    const CsrMatrixView bad_matrix{bad_offsets.data(), columns.data(), values.data(), 3, 3, 7};
    assert(nvlink::math_fabric::sparse::validate_csr(bad_matrix) == Status::invalid_structure);
    const std::array<double, 7> bad_values{{2, -1, -1, 2, -1,
        std::numeric_limits<double>::infinity(), 2}};
    const CsrMatrixView non_finite_matrix{offsets.data(), columns.data(), bad_values.data(), 3, 3, 7};
    assert(nvlink::math_fabric::sparse::validate_csr(non_finite_matrix) == Status::invalid_structure);
    return 0;
}
