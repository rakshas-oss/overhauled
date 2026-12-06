// SPDX-License-Identifier: MIT
#include "math_fabric.h"

#include <array>
#include <cassert>
#include <cmath>
#include <limits>

using nvlink::math_fabric::ConstMatrixView;
using nvlink::math_fabric::ConstVectorView;
using nvlink::math_fabric::MatrixView;
using nvlink::math_fabric::Status;
using nvlink::math_fabric::VectorView;

int main() {
    std::array<double, 4> a{{1.0, 2.0, 3.0, 4.0}};
    std::array<double, 4> b{{5.0, 6.0, 7.0, 8.0}};
    std::array<double, 4> out{{0.0, 0.0, 0.0, 0.0}};

    assert(nvlink::math_fabric::add({a.data(), a.size()}, {b.data(), b.size()},
                                   {out.data(), out.size()}) == Status::ok);
    assert((out == std::array<double, 4>{{6.0, 8.0, 10.0, 12.0}}));
    assert(nvlink::math_fabric::subtract({b.data(), b.size()}, {a.data(), a.size()},
                                        {out.data(), out.size()}) == Status::ok);
    assert((out == std::array<double, 4>{{4.0, 4.0, 4.0, 4.0}}));
    assert(nvlink::math_fabric::hadamard({a.data(), a.size()}, {b.data(), b.size()},
                                         {out.data(), out.size()}) == Status::ok);
    assert((out == std::array<double, 4>{{5.0, 12.0, 21.0, 32.0}}));

    assert(nvlink::math_fabric::scale({a.data(), a.size()}, 2.0,
                                      {a.data(), a.size()}) == Status::ok);
    assert((a == std::array<double, 4>{{2.0, 4.0, 6.0, 8.0}}));

    double scalar = -1.0;
    assert(nvlink::math_fabric::dot({a.data(), a.size()}, {b.data(), b.size()}, scalar)
           == Status::ok);
    assert(std::fabs(scalar - 140.0) < 1e-12);
    assert(nvlink::math_fabric::norm_l2({a.data(), a.size()}, scalar) == Status::ok);
    assert(std::fabs(scalar - std::sqrt(120.0)) < 1e-12);

    std::array<double, 6> lhs{{1.0, 2.0, 99.0, 3.0, 4.0, 99.0}};
    std::array<double, 6> rhs{{5.0, 6.0, 7.0, 8.0, 9.0, 10.0}};
    std::array<double, 4> product{{-1.0, -1.0, -1.0, -1.0}};
    assert(nvlink::math_fabric::matmul({lhs.data(), 2, 2, 3},
                                       {rhs.data(), 2, 2, 2},
                                       {product.data(), 2, 2, 2}) == Status::ok);
    assert((product == std::array<double, 4>{{19.0, 22.0, 43.0, 50.0}}));

    const auto before = product;
    assert(nvlink::math_fabric::matmul({lhs.data(), 2, 2, 3},
                                       {rhs.data(), 2, 2, 2},
                                       {lhs.data(), 2, 2, 3}) == Status::invalid_argument);
    assert(product == before);

    std::array<double, 2> huge{{std::numeric_limits<double>::max(),
                                std::numeric_limits<double>::max()}};
    std::array<double, 2> ones{{std::numeric_limits<double>::max(), 1.0}};
    std::array<double, 2> untouched{{17.0, 19.0}};
    assert(nvlink::math_fabric::add({huge.data(), 2}, {ones.data(), 2},
                                    {untouched.data(), 2}) == Status::numeric_overflow);
    assert((untouched == std::array<double, 2>{{17.0, 19.0}}));

    assert(nvlink::math_fabric::add({a.data(), 2}, {b.data(), 3},
                                    {out.data(), 4}) == Status::size_mismatch);
    assert(nvlink::math_fabric::dot({a.data(), 2}, {b.data(), 3}, scalar)
           == Status::size_mismatch);
    assert(nvlink::math_fabric::matmul({lhs.data(), 2, 2, 3},
                                       {rhs.data(), 2, 2, 2},
                                       {product.data(), 1, 4, 4})
           == Status::shape_mismatch);

    // The Math Fabric umbrella retains the established pairwise stream API.
    nvlink::math_fabric::MultivariateAccumulator stats(2);
    std::array<double, nvlink::math_fabric::kMaxDimensions> row{};
    row[0] = 1.0; row[1] = 2.0;
    assert(stats.observe(row, 0b11));
    row[0] = 2.0; row[1] = 4.0;
    assert(stats.observe(row, 0b11));
    const auto summary = stats.snapshot();
    assert(summary.pair_counts[1] == 2);
    assert(std::fabs(summary.correlation[1] - 1.0) < 1e-12);

    return 0;
}
