// SPDX-License-Identifier: MIT
// CPU solver stage for the cross-repository Chaos Crawler CI workload.
#include "sparse_lanczos.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using namespace nvlink::math_fabric::sparse;
using Clock = std::chrono::steady_clock;

namespace {
struct MatrixStorage {
    std::vector<std::size_t> offsets;
    std::vector<std::uint32_t> columns;
    std::vector<double> values;
    CsrMatrixView view() const noexcept {
        return {offsets.data(), columns.data(), values.data(),
                offsets.size() - 1, offsets.size() - 1, values.size()};
    }
};

bool read_u64(const std::vector<std::uint8_t>& bytes, std::size_t& cursor,
              std::uint64_t& value) {
    if (cursor > bytes.size() || bytes.size() - cursor < 8) return false;
    value = 0;
    for (unsigned i = 0; i < 8; ++i)
        value |= static_cast<std::uint64_t>(bytes[cursor++]) << (i * 8);
    return true;
}
bool read_u32(const std::vector<std::uint8_t>& bytes, std::size_t& cursor,
              std::uint32_t& value) {
    if (cursor > bytes.size() || bytes.size() - cursor < 4) return false;
    value = 0;
    for (unsigned i = 0; i < 4; ++i)
        value |= static_cast<std::uint32_t>(bytes[cursor++]) << (i * 8);
    return true;
}
bool read_f64(const std::vector<std::uint8_t>& bytes, std::size_t& cursor,
              double& value) {
    if (cursor > bytes.size() || bytes.size() - cursor < 8) return false;
    std::uint64_t bits = 0;
    if (!read_u64(bytes, cursor, bits)) return false;
    std::memcpy(&value, &bits, sizeof(value));
    return true;
}

bool load_matrix(const std::string& path, MatrixStorage& matrix) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    input.seekg(0, std::ios::end);
    const auto length = input.tellg();
    if (length < 24 || length > static_cast<std::streamoff>(64U * 1024U * 1024U))
        return false;
    input.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
    if (!input.read(reinterpret_cast<char*>(bytes.data()), length)) return false;
    static constexpr std::uint8_t magic[8] = {'Y','C','S','R','1',0,0,0};
    if (!std::equal(std::begin(magic), std::end(magic), bytes.begin())) return false;
    std::size_t cursor = 8;
    std::uint64_t rows64 = 0, nnz64 = 0;
    if (!read_u64(bytes, cursor, rows64) || !read_u64(bytes, cursor, nnz64)
        || rows64 == 0 || rows64 > 4096 || nnz64 == 0 || nnz64 > 1000000)
        return false;
    const auto rows = static_cast<std::size_t>(rows64);
    const auto nnz = static_cast<std::size_t>(nnz64);
    const std::uint64_t expected = 24ULL + (rows64 + 1ULL) * 8ULL
        + nnz64 * 4ULL + nnz64 * 8ULL;
    if (expected != bytes.size()) return false;
    matrix.offsets.resize(rows + 1);
    matrix.columns.resize(nnz);
    matrix.values.resize(nnz);
    for (auto& offset : matrix.offsets) {
        std::uint64_t value = 0;
        if (!read_u64(bytes, cursor, value)
            || value > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()))
            return false;
        offset = static_cast<std::size_t>(value);
    }
    for (auto& column : matrix.columns)
        if (!read_u32(bytes, cursor, column)) return false;
    for (auto& value : matrix.values)
        if (!read_f64(bytes, cursor, value)) return false;
    return cursor == bytes.size();
}

struct Workspace {
    std::vector<double> basis, work, alpha, beta, projected, eigenvectors, output;
    Workspace(std::size_t rows, std::size_t iterations)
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
    const auto middle = values.size() / 2;
    return values.size() % 2 == 0
        ? (values[middle - 1] + values[middle]) * 0.5 : values[middle];
}
} // namespace

int main(int argc, char** argv) {
    std::string input_path, report_path;
    std::size_t iterations = 32, samples = 5;
    for (int i = 1; i < argc; ++i) {
        if (i + 1 >= argc) {
            std::cerr << "missing option value\n";
            return 2;
        }
        const std::string option(argv[i]);
        const std::string value(argv[++i]);
        try {
            if (option == "--csr-input") input_path = value;
            else if (option == "--report") report_path = value;
            else if (option == "--iterations") iterations = std::stoull(value);
            else if (option == "--samples") samples = std::stoull(value);
            else return 2;
        } catch (...) { return 2; }
    }
    if (input_path.empty() || iterations < 2 || iterations > kMaxLanczosIterations
        || samples == 0 || samples > 31) {
        std::cerr << "usage: yukki_chaos_crawler_solver_bench --csr-input PATH "
                     "[--report PATH] [--iterations N] [--samples N]\n";
        return 2;
    }

    MatrixStorage matrix;
    if (!load_matrix(input_path, matrix)) {
        std::cerr << "invalid or oversized YCSR1 workload\n";
        return 3;
    }
    const auto view = matrix.view();
    if (validate_csr(view, true) != Status::ok
        || view.rows > kMaxLanczosBasisElements / iterations) {
        std::cerr << "CSR validation or Lanczos workspace bound failed\n";
        return 4;
    }

    LanczosOptions options;
    options.max_iterations = std::min(iterations, view.rows);
    options.tolerance = 1.0e-8;
    options.seed = 0x4348414f53435241ULL;
    Workspace workspace(view.rows, options.max_iterations);
    LanczosResult result;
    auto solve = [&]() {
        return lanczos_largest_eigenpair(view, options, workspace.view(),
            workspace.output.data(), workspace.output.size(), result) == Status::ok;
    };
    if (!solve()) {
        std::cerr << "CPU Lanczos execution failed\n";
        return 5;
    }
    std::vector<double> timings;
    timings.reserve(samples);
    for (std::size_t sample = 0; sample < samples; ++sample) {
        const auto start = Clock::now();
        if (!solve()) return 5;
        const auto stop = Clock::now();
        timings.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
    }
    double vector_norm_sq = 0.0;
    for (double value : workspace.output) {
        if (!std::isfinite(value)) return 6;
        vector_norm_sq += value * value;
    }
    const double norm_error = std::fabs(std::sqrt(vector_norm_sq) - 1.0);
    if (!result.converged || !std::isfinite(result.eigenvalue)
        || !std::isfinite(result.residual_norm) || result.residual_norm > 1.0e-5
        || norm_error > 1.0e-6) {
        std::cerr << "Lanczos correctness gate failed: converged=" << result.converged
                  << " residual=" << result.residual_norm
                  << " vector_norm_error=" << norm_error << '\n';
        return 7;
    }

    const double median_ms = median(timings);
    const std::string report =
        "{\"schema_version\":1,\"solver\":\"overhauled_cpu_lanczos\","
        "\"backend\":\"cpu_reference\",\"rows\":" + std::to_string(view.rows)
        + ",\"nnz\":" + std::to_string(view.nonzeros)
        + ",\"iterations\":" + std::to_string(result.iterations)
        + ",\"converged\":true,\"eigenvalue\":" + std::to_string(result.eigenvalue)
        + ",\"residual_norm\":" + std::to_string(result.residual_norm)
        + ",\"eigenvector_norm_error\":" + std::to_string(norm_error)
        + ",\"median_solver_ms\":" + std::to_string(median_ms)
        + ",\"samples\":" + std::to_string(samples) + "}\n";
    std::cout << report;
    if (!report_path.empty()) {
        std::ofstream output(report_path, std::ios::binary | std::ios::trunc);
        if (!output || !(output << report)) return 8;
    }
    return 0;
}
