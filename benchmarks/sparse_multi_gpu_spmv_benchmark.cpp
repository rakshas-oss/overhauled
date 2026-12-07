// SPDX-License-Identifier: MIT
// Opt-in end-to-end CPU/serialized/concurrent multi-GPU CSR SpMV benchmark.
#include "sparse_lanczos_multi_spmv.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using namespace nvlink::math_fabric::sparse;
using Clock = std::chrono::steady_clock;

namespace {
struct Config { std::size_t rows{1U << 18}; std::size_t samples{7}; };

bool parse_size(const char* text, std::size_t& value) {
    if (!text || !*text || *text == '-') return false;
    char* end = nullptr;
    const auto parsed = std::strtoull(text, &end, 10);
    if (end == text || *end != '\0'
        || parsed > static_cast<unsigned long long>(
            std::numeric_limits<std::size_t>::max())) return false;
    value = static_cast<std::size_t>(parsed);
    return true;
}
bool parse_args(int argc, char** argv, Config& config) {
    for (int i = 1; i < argc; ++i) {
        if (i + 1 >= argc) return false;
        std::size_t value = 0;
        if (!parse_size(argv[++i], value)) return false;
        const std::string option(argv[i - 1]);
        if (option == "--rows") config.rows = value;
        else if (option == "--samples") config.samples = value;
        else return false;
    }
    return config.rows >= 5 && config.rows <= kMaxSparseRows
        && config.rows <= std::numeric_limits<std::uint32_t>::max()
        && config.samples >= 1 && config.samples <= 31;
}
struct MatrixStorage {
    std::vector<std::size_t> offsets;
    std::vector<std::uint32_t> columns;
    std::vector<double> values;
    CsrMatrixView view() const noexcept {
        return {offsets.data(), columns.data(), values.data(),
                offsets.size() - 1, offsets.size() - 1, values.size()};
    }
};
MatrixStorage make_matrix(std::size_t rows) {
    MatrixStorage m;
    m.offsets.resize(rows + 1);
    m.columns.reserve(rows * 5);
    m.values.reserve(rows * 5);
    for (std::size_t row = 0; row < rows; ++row) {
        m.offsets[row] = m.values.size();
        const std::size_t first = row > 2 ? row - 2 : 0;
        const std::size_t last = std::min(rows - 1, row + 2);
        for (std::size_t col = first; col <= last; ++col) {
            const std::size_t d = row > col ? row - col : col - row;
            m.columns.push_back(static_cast<std::uint32_t>(col));
            m.values.push_back(d == 0 ? 6.0 : (d == 1 ? -1.0 : -0.25));
        }
    }
    m.offsets[rows] = m.values.size();
    return m;
}
double median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const auto n = values.size();
    return n % 2 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) * 0.5;
}
template<class F>
bool measure(F&& operation, std::size_t samples, std::vector<double>& times) {
    if (operation() != CudaStatus::ok) return false;
    times.reserve(samples);
    for (std::size_t i = 0; i < samples; ++i) {
        const auto begin = Clock::now();
        const auto status = operation();
        const auto end = Clock::now();
        if (status != CudaStatus::ok) return false;
        times.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
    }
    return true;
}
bool agrees(const std::vector<double>& expected,
            const std::vector<double>& actual) {
    if (expected.size() != actual.size()) return false;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const double scale = std::max(1.0, std::fabs(expected[i]));
        if (!std::isfinite(actual[i])
            || std::fabs(expected[i] - actual[i]) > 1.0e-11 * scale) return false;
    }
    return true;
}
} // namespace

int main(int argc, char** argv) {
    Config config;
    if (!parse_args(argc, argv, config)) {
        std::cerr << "usage: sparse_multi_gpu_spmv_benchmark [--rows N] [--samples N]\n";
        return 2;
    }
    auto storage = make_matrix(config.rows);
    const auto matrix = storage.view();
    if (validate_csr(matrix, true) != Status::ok) return 3;

    std::vector<double> input(matrix.columns), cpu_output(matrix.rows);
    std::vector<double> serialized_output(matrix.rows), concurrent_output(matrix.rows);
    for (std::size_t i = 0; i < input.size(); ++i)
        input[i] = static_cast<double>(static_cast<int>(i % 17) - 8) / 9.0;
    std::vector<double> cpu_times;
    auto cpu_operation = [&]() {
        const auto begin = Clock::now();
        const auto status = csr_spmv(matrix, input.data(), input.size(),
                                     cpu_output.data(), cpu_output.size());
        const auto end = Clock::now();
        cpu_times.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
        return status;
    };
    if (cpu_operation() != Status::ok) return 4;
    cpu_times.clear();
    for (std::size_t i = 0; i < config.samples; ++i)
        if (cpu_operation() != Status::ok) return 5;

    std::cout << "Sparse CSR SpMV crossover (diagnostic; no dispatch policy)\n"
              << "rows=" << matrix.rows << " nnz=" << matrix.nonzeros
              << " samples=" << config.samples << '\n'
              << "CPU median_ms=" << median(cpu_times) << '\n';

    CudaLanczosDeviceTopology topology{};
    if (cuda_lanczos_query_device_topology(&topology) != CudaStatus::ok
        || topology.device_count < 2) {
        std::cout << "Multi-GPU unavailable: at least two visible CUDA devices are required.\n";
        return 0;
    }
    std::vector<double> serialized_times, concurrent_times;
    constexpr std::size_t per_device_budget = 1ULL << 30;
    constexpr std::size_t total_device_budget = 4ULL << 30;
    const auto serialized = [&]() {
        return csr_spmv_multi_cuda(matrix, input.data(), input.size(),
            serialized_output.data(), serialized_output.size(), topology,
            per_device_budget);
    };
    const auto concurrent = [&]() {
        return csr_spmv_multi_cuda_concurrent(matrix, input.data(), input.size(),
            concurrent_output.data(), concurrent_output.size(), topology,
            per_device_budget, total_device_budget);
    };
    if (!measure(serialized, config.samples, serialized_times)) {
        std::cerr << "Serialized multi-GPU path failed; no timing reported.\n";
        return 6;
    }
    if (!agrees(cpu_output, serialized_output)) {
        std::cerr << "Serialized multi-GPU result disagrees with CPU reference.\n";
        return 7;
    }
    if (!measure(concurrent, config.samples, concurrent_times)) {
        std::cerr << "Concurrent multi-GPU path failed; no timing reported.\n";
        return 8;
    }
    if (!agrees(cpu_output, concurrent_output)) {
        std::cerr << "Concurrent multi-GPU result disagrees with CPU reference.\n";
        return 9;
    }
    const double cpu_ms = median(cpu_times);
    const double serial_ms = median(serialized_times);
    const double concurrent_ms = median(concurrent_times);
    std::cout << "visible_devices=" << topology.device_count << '\n'
              << "serialized_multi_gpu_median_ms=" << serial_ms << '\n'
              << "concurrent_multi_gpu_median_ms=" << concurrent_ms << '\n'
              << "cpu_over_serialized=" << cpu_ms / serial_ms << "x\n"
              << "cpu_over_concurrent=" << cpu_ms / concurrent_ms << "x\n"
              << "serialized_over_concurrent=" << serial_ms / concurrent_ms << "x\n"
              << "Validation: both GPU outputs match CPU within relative tolerance 1e-11.\n"
              << "Timings include allocation, transfers, synchronization and teardown.\n"
              << "Record GPU models, driver/toolkit, CPU, compiler and build flags.\n"
              << "No automatic dispatch or crawler/Chaos Engine integration is performed.\n";
    return 0;
}
