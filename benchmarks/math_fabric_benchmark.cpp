// SPDX-License-Identifier: MIT
// Diagnostic CPU-only microbenchmark for the in-process Math Fabric reference API.
#include "math_fabric.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <iostream>
#include <stdexcept>
#include <array>
#include <string>
#include <vector>

namespace {

using nvlink::math_fabric::ConstMatrixView;
using nvlink::math_fabric::ConstVectorView;
using nvlink::math_fabric::MatrixTile;
using nvlink::math_fabric::MatmulPlan;
using nvlink::math_fabric::MatrixView;
using nvlink::math_fabric::Status;
using nvlink::math_fabric::VectorView;

volatile double benchmark_sink = 0.0;

void require_ok(Status status, const char* operation) {
    if (status != Status::ok) {
        throw std::runtime_error(std::string(operation) + " failed with Math Fabric status "
                                 + std::to_string(static_cast<unsigned>(status)));
    }
}

void require_status(Status actual, Status expected, const char* operation) {
    if (actual != expected) {
        throw std::runtime_error(std::string(operation) + " returned unexpected Math Fabric status "
                                 + std::to_string(static_cast<unsigned>(actual)));
    }
}

template <typename Fn>
void measure(const std::string& name, std::size_t elements,
             std::size_t iterations, Fn&& operation) {
    constexpr std::size_t kSamples = 7;
    operation(); // warm-up outside the recorded samples

    std::vector<double> per_call_ns;
    per_call_ns.reserve(kSamples);
    for (std::size_t sample = 0; sample < kSamples; ++sample) {
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < iterations; ++i) {
            operation();
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        const auto nanoseconds =
            std::chrono::duration<double, std::nano>(elapsed).count();
        per_call_ns.push_back(nanoseconds / static_cast<double>(iterations));
    }

    std::sort(per_call_ns.begin(), per_call_ns.end());
    std::cout << name << ',' << elements << ',' << iterations << ','
              << std::fixed << std::setprecision(2)
              << per_call_ns[per_call_ns.size() / 2] << ','
              << per_call_ns.front() << '\n';
}

std::size_t parse_iterations(int argc, char** argv) {
    std::size_t iterations = 50;
    for (int i = 1; i < argc; ++i) {
        const std::string argument(argv[i]);
        if (argument == "--iterations" && i + 1 < argc) {
            const std::string value(argv[++i]);
            std::size_t consumed = 0;
            const auto parsed = std::stoull(value, &consumed);
            if (consumed != value.size() || parsed == 0 || parsed > 100000) {
                throw std::invalid_argument("--iterations must be an integer in 1..=100000");
            }
            iterations = static_cast<std::size_t>(parsed);
        } else if (argument == "--help") {
            std::cout << "Usage: math_fabric_benchmark [--iterations 1..100000]\n";
            std::exit(0);
        } else {
            throw std::invalid_argument("unknown or incomplete argument: " + argument);
        }
    }
    return iterations;
}

void benchmark_vectors(std::size_t iterations) {
    for (const std::size_t size : {64U, 1024U, 16384U, 65536U}) {
        std::vector<double> lhs(size);
        std::vector<double> rhs(size);
        std::vector<double> output(size, 0.0);
        for (std::size_t i = 0; i < size; ++i) {
            lhs[i] = static_cast<double>((i % 97U) + 1U) * 0.125;
            rhs[i] = static_cast<double>((i % 53U) + 1U) * 0.25;
        }
        const ConstVectorView left{lhs.data(), lhs.size()};
        const ConstVectorView right{rhs.data(), rhs.size()};
        const VectorView result{output.data(), output.size()};

        measure("vector_add", size, iterations, [&] {
            require_ok(nvlink::math_fabric::add(left, right, result), "add");
            benchmark_sink = output[0];
        });
        measure("dot", size, iterations, [&] {
            double scalar = 0.0;
            require_ok(nvlink::math_fabric::dot(left, right, scalar), "dot");
            benchmark_sink = scalar;
        });
        measure("norm_l2", size, iterations, [&] {
            double scalar = 0.0;
            require_ok(nvlink::math_fabric::norm_l2(left, scalar), "norm_l2");
            benchmark_sink = scalar;
        });

        // Measure rejection cost for an adversarial non-finite input and a
        // partial-overlap output. Fixtures are prepared before timed loops.
        auto invalid_lhs = lhs;
        invalid_lhs.back() = std::numeric_limits<double>::quiet_NaN();
        std::vector<double> reject_output(size, 41.0);
        const ConstVectorView invalid_view{invalid_lhs.data(), invalid_lhs.size()};
        const VectorView reject_result{reject_output.data(), reject_output.size()};
        measure("reject_non_finite_input", size, iterations, [&] {
            require_status(nvlink::math_fabric::add(invalid_view, right, reject_result),
                           Status::invalid_argument, "reject_non_finite_input");
            benchmark_sink = reject_output[0];
        });
        if (!std::all_of(reject_output.begin(), reject_output.end(),
                         [](double value) { return value == 41.0; })) {
            throw std::runtime_error("non-finite rejection modified the output sentinel");
        }

        std::vector<double> overlapping(size + 1, 3.0);
        const auto overlap_before = overlapping;
        const ConstVectorView overlap_input{overlapping.data(), size};
        const VectorView overlap_output{overlapping.data() + 1, size};
        measure("reject_partial_overlap", size, iterations, [&] {
            require_status(nvlink::math_fabric::add(overlap_input, right, overlap_output),
                           Status::invalid_argument, "reject_partial_overlap");
            benchmark_sink = overlapping[0];
        });
        if (overlapping != overlap_before) {
            throw std::runtime_error("partial-overlap rejection modified the input buffer");
        }
    }
}

void benchmark_matrices(std::size_t iterations) {
    for (const std::size_t dimension : {16U, 32U, 64U}) {
        const auto elements = dimension * dimension;
        std::vector<double> lhs(elements);
        std::vector<double> rhs(elements);
        std::vector<double> output(elements, 0.0);
        for (std::size_t i = 0; i < elements; ++i) {
            lhs[i] = static_cast<double>((i % 19U) + 1U) * 0.01;
            rhs[i] = static_cast<double>((i % 23U) + 1U) * 0.02;
        }

        const ConstMatrixView left{lhs.data(), dimension, dimension, dimension};
        const ConstMatrixView right{rhs.data(), dimension, dimension, dimension};
        const MatrixView result{output.data(), dimension, dimension, dimension};
        const auto matrix_iterations = std::max<std::size_t>(1, iterations / 10);

        measure("matmul_direct", elements, matrix_iterations, [&] {
            require_ok(nvlink::math_fabric::matmul(left, right, result), "matmul");
            benchmark_sink = output[0];
        });

        MatmulPlan plan;
        require_ok(nvlink::math_fabric::prepare_matmul(left, right, result, plan),
                   "prepare_matmul");
        measure("matmul_prepared_full_tile", elements, matrix_iterations, [&] {
            require_ok(nvlink::math_fabric::matmul_tile(
                           plan, MatrixTile{0, dimension, 0, dimension}),
                       "matmul_tile");
            benchmark_sink = output[0];
        });
    }

    const double largest_finite = std::numeric_limits<double>::max();
    std::array<double, 1> overflow_lhs{{largest_finite}};
    std::array<double, 1> overflow_rhs{{largest_finite}};
    std::array<double, 1> overflow_output{{97.0}};
    measure("reject_numeric_overflow", 1, iterations, [&] {
        require_status(nvlink::math_fabric::add(
                           {overflow_lhs.data(), 1}, {overflow_rhs.data(), 1},
                           {overflow_output.data(), 1}),
                       Status::numeric_overflow, "reject_numeric_overflow");
        benchmark_sink = overflow_output[0];
    });
    if (overflow_output[0] != 97.0) {
        throw std::runtime_error("overflow rejection modified the output sentinel");
    }

    const auto largest_size = std::numeric_limits<std::size_t>::max();
    MatmulPlan invalid_plan;
    const ConstMatrixView impossible_lhs{overflow_lhs.data(), largest_size, 1, 2};
    const ConstMatrixView valid_rhs{overflow_rhs.data(), 1, 1, 1};
    const MatrixView impossible_output{overflow_output.data(), largest_size, 1, 1};
    measure("reject_overflowing_matrix_span", 1, iterations, [&] {
        require_status(nvlink::math_fabric::prepare_matmul(
                           impossible_lhs, valid_rhs, impossible_output, invalid_plan),
                       Status::invalid_argument, "reject_overflowing_matrix_span");
    });
}

} // namespace

int main(int argc, char** argv) {
    try {
        const auto iterations = parse_iterations(argc, argv);
        std::cout << "benchmark,elements,iterations,median_ns_per_call,min_ns_per_call\n";
        benchmark_vectors(iterations);
        benchmark_matrices(iterations);
        std::cerr << "sink=" << benchmark_sink << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "math_fabric_benchmark: " << error.what() << '\n';
        return 2;
    }
}
