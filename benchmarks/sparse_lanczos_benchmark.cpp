// SPDX-License-Identifier: MIT
// Opt-in CPU/CUDA sparse Lanczos crossover benchmark.
#include "sparse_lanczos.h"
#include "sparse_lanczos_cuda.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using namespace nvlink::math_fabric::sparse;
using Clock = std::chrono::steady_clock;

namespace {

struct Config {
    std::size_t rows{2048};
    std::size_t iterations{24};
    std::size_t samples{5};
};

bool parse_size(const char* text, std::size_t& value) {
    if (text == nullptr || *text == '\0' || *text == '-') return false;
    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(text, &end, 10);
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
        else if (option == "--iterations") config.iterations = value;
        else if (option == "--samples") config.samples = value;
        else return false;
    }
    return config.rows >= 5 && config.rows <= kMaxSparseRows
        && config.iterations >= 2 && config.iterations <= kMaxLanczosIterations
        && config.samples >= 1 && config.samples <= 31
        && config.rows <= kMaxLanczosBasisElements / config.iterations;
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
    MatrixStorage matrix;
    matrix.offsets.resize(rows + 1);
    matrix.columns.reserve(rows * 5);
    matrix.values.reserve(rows * 5);
    for (std::size_t row = 0; row < rows; ++row) {
        matrix.offsets[row] = matrix.values.size();
        const std::size_t first = row > 2 ? row - 2 : 0;
        const std::size_t last = std::min(rows - 1, row + 2);
        for (std::size_t column = first; column <= last; ++column) {
            const std::size_t distance = row > column ? row - column : column - row;
            matrix.columns.push_back(static_cast<std::uint32_t>(column));
            matrix.values.push_back(distance == 0 ? 6.0 : (distance == 1 ? -1.0 : -0.25));
        }
    }
    matrix.offsets[rows] = matrix.values.size();
    return matrix;
}

struct CpuWorkspace {
    std::vector<double> basis, work, alpha, beta, projected, eigenvectors, output;
    CpuWorkspace(std::size_t rows, std::size_t iterations)
        : basis(rows * iterations), work(rows), alpha(iterations), beta(iterations),
          projected(iterations * iterations), eigenvectors(iterations * iterations),
          output(rows) {}
    LanczosWorkspace view() noexcept {
        return {basis.data(), basis.size(), work.data(), work.size(),
                alpha.data(), alpha.size(), beta.data(), beta.size(),
                projected.data(), projected.size(), eigenvectors.data(), eigenvectors.size()};
    }
};

double median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 == 0
        ? (values[middle - 1] + values[middle]) * 0.5 : values[middle];
}

template <typename Solve>
bool measure(Solve&& solve, std::size_t samples, std::vector<double>& timings,
             LanczosResult& result) {
    if (!solve(result)) return false; // warm-up; excluded from timing
    timings.reserve(samples);
    for (std::size_t i = 0; i < samples; ++i) {
        const auto start = Clock::now();
        if (!solve(result)) return false;
        const auto stop = Clock::now();
        timings.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    Config config;
    if (!parse_args(argc, argv, config)) {
        std::cerr << "usage: sparse_lanczos_benchmark [--rows N] [--iterations N] [--samples N]\n"
                  << "rows: 5.." << kMaxSparseRows << ", iterations: 2.."
                  << kMaxLanczosIterations << ", samples: 1..31; Krylov basis is capped at 32 MiB.\n";
        return 2;
    }

    MatrixStorage storage = make_matrix(config.rows);
    const CsrMatrixView matrix = storage.view();
    if (validate_csr(matrix, true) != Status::ok) {
        std::cerr << "generated CSR matrix failed validation\n";
        return 3;
    }

    LanczosOptions options;
    options.max_iterations = config.iterations;
    options.tolerance = 1.0e-8;
    options.seed = 0x4d595df4d0f33173ULL;
    CpuWorkspace cpu(matrix.rows, config.iterations);
    std::vector<double> cpu_times;
    LanczosResult cpu_result;
    const bool cpu_ok = measure([&](LanczosResult& result) {
        return lanczos_largest_eigenpair(matrix, options, cpu.view(),
            cpu.output.data(), cpu.output.size(), result) == Status::ok;
    }, config.samples, cpu_times, cpu_result);
    if (!cpu_ok) {
        std::cerr << "CPU reference Lanczos failed\n";
        return 4;
    }

    std::cout << "Sparse Lanczos crossover benchmark (diagnostic; no dispatch policy)\n"
              << "matrix= symmetric 5-point stencil"
              << " rows=" << matrix.rows << " nnz=" << matrix.nonzeros
              << " iterations=" << config.iterations << " samples=" << config.samples << '\n'
              << "CPU median_ms=" << median(cpu_times)
              << " converged=" << (cpu_result.converged ? "true" : "false")
              << " residual=" << cpu_result.residual_norm
              << " eigenvalue=" << cpu_result.eigenvalue << '\n';

    if (!cuda_spmv_available()) {
        std::cout << "CUDA unavailable: no visible device or CUDA runtime; GPU timing omitted.\n";
        return 0;
    }

    CudaLanczosOptions cuda_options;
    cuda_options.lanczos = options;
    std::vector<double> gpu_output(matrix.rows);
    std::vector<double> gpu_times;
    LanczosResult gpu_result;
    const bool gpu_ok = measure([&](LanczosResult& result) {
        return cuda_lanczos_largest_eigenpair(matrix, cuda_options, gpu_output.data(),
            gpu_output.size(), result) == CudaStatus::ok;
    }, config.samples, gpu_times, gpu_result);
    if (!gpu_ok) {
        std::cerr << "CUDA Lanczos failed; no speedup reported. Check device memory and runtime.\n";
        return 5;
    }

    const double cpu_ms = median(cpu_times);
    const double gpu_ms = median(gpu_times);
    const double delta = std::fabs(cpu_result.eigenvalue - gpu_result.eigenvalue);
    const double scale = std::max(1.0, std::fabs(cpu_result.eigenvalue));
    std::cout << "GPU median_ms=" << gpu_ms
              << " converged=" << (gpu_result.converged ? "true" : "false")
              << " residual=" << gpu_result.residual_norm
              << " eigenvalue=" << gpu_result.eigenvalue << '\n'
              << "absolute_eigenvalue_delta=" << delta
              << " relative_delta=" << delta / scale << '\n'
              << "observed_cpu_over_gpu=" << cpu_ms / gpu_ms << "x\n"
              << "Note: timings include allocation, host/device transfers and teardown; "
                 "repeat on the target GPU and record hardware/compiler details.\n"
              << "No automatic dispatch or crawler integration is performed.\n";
    return 0;
}
