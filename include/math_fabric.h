// SPDX-License-Identifier: MIT
// CPU-first numerical primitives integrated into Overhauled's execution runtime.
#pragma once

#include "multivariate_stats.h"

#include <cstddef>
#include <cstdint>

namespace nvlink::math_fabric {

enum class Status : std::uint8_t {
    ok = 0,
    invalid_argument,
    size_mismatch,
    shape_mismatch,
    numeric_overflow
};

struct ConstVectorView {
    const double* data{nullptr};
    std::size_t size{0};
};

struct VectorView {
    double* data{nullptr};
    std::size_t size{0};
};

struct ConstMatrixView {
    const double* data{nullptr};
    std::size_t rows{0};
    std::size_t columns{0};
    std::size_t stride{0}; // Number of doubles between row starts.
};

struct MatrixView {
    double* data{nullptr};
    std::size_t rows{0};
    std::size_t columns{0};
    std::size_t stride{0};
};

// Operations are allocation-free and do not mutate output on validation or
// numeric-overflow failure. Exact in-place vector aliases are supported;
// partial overlap is rejected. Matrix multiplication requires disjoint output.
Status add(ConstVectorView lhs, ConstVectorView rhs, VectorView output) noexcept;
Status subtract(ConstVectorView lhs, ConstVectorView rhs, VectorView output) noexcept;
Status hadamard(ConstVectorView lhs, ConstVectorView rhs, VectorView output) noexcept;
Status scale(ConstVectorView input, double factor, VectorView output) noexcept;
Status dot(ConstVectorView lhs, ConstVectorView rhs, double& result) noexcept;
Status norm_l2(ConstVectorView input, double& result) noexcept;

// Row-major matrix multiplication: output = lhs * rhs. Strided input/output
// views are supported. The operation validates all inputs and results before
// writing, and rejects any output/input storage overlap.
Status matmul(ConstMatrixView lhs, ConstMatrixView rhs, MatrixView output) noexcept;

// Math Fabric is the public computational umbrella. Keep the original
// stream_stats target and namespace available for source compatibility.
using stream_stats::MultivariateAccumulator;
using stream_stats::MultivariateSummary;
using stream_stats::kMaxDimensions;

} // namespace nvlink::math_fabric
