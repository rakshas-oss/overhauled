// SPDX-License-Identifier: MIT
#include "ethosu_u85_sparse_spmv_executor.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <iostream>
#include <string>

#include <unistd.h>

using namespace nvlink::math_fabric::sparse;

namespace {
void u32(std::ofstream& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.put(static_cast<char>((v >> (8U * i)) & 0xffU));
}
void u64(std::ofstream& out, std::uint64_t v) {
    for (unsigned i = 0; i < 8; ++i) out.put(static_cast<char>((v >> (8U * i)) & 0xffU));
}
void f32(std::ofstream& out, float v) {
    std::uint32_t bits = 0; std::memcpy(&bits, &v, sizeof(bits)); u32(out, bits);
}
void f64(std::ofstream& out, double v) {
    std::uint64_t bits = 0; std::memcpy(&bits, &v, sizeof(bits)); u64(out, bits);
}
void hash_byte(std::uint64_t& h, std::uint8_t b) {
    h ^= b; h *= 1099511628211ULL;
}
template<class T> void hash_le(std::uint64_t& h, T value) {
    for (std::size_t i = 0; i < sizeof(T); ++i)
        hash_byte(h, static_cast<std::uint8_t>(
            (static_cast<std::uint64_t>(value) >> (8U * i)) & 0xffU));
}
std::uint64_t fingerprint(CsrMatrixView m) {
    std::uint64_t h = 14695981039346656037ULL;
    hash_le(h, static_cast<std::uint64_t>(m.rows));
    hash_le(h, static_cast<std::uint64_t>(m.columns));
    hash_le(h, static_cast<std::uint64_t>(m.nonzeros));
    for (std::size_t i = 0; i <= m.rows; ++i)
        hash_le(h, static_cast<std::uint64_t>(m.row_offsets[i]));
    for (std::size_t i = 0; i < m.nonzeros; ++i) hash_le(h, m.column_indices[i]);
    for (std::size_t i = 0; i < m.nonzeros; ++i) {
        std::uint64_t bits = 0; std::memcpy(&bits, &m.values[i], sizeof(bits)); hash_le(h, bits);
    }
    return h;
}
bool write_fixture(const std::string& bundle, const std::string& manifest,
                   CsrMatrixView matrix) {
    {
        std::ofstream out(bundle, std::ios::binary);
        out.write("YU85BND1", 8);
        u32(out, 1); u32(out, 1024); u32(out, 1); u32(out, 2);
        u32(out, 0); u32(out, 1); u32(out, 0); u32(out, 0);
        u32(out, static_cast<std::uint32_t>(matrix.columns));
        u32(out, static_cast<std::uint32_t>(matrix.rows));
        f32(out, 0.01F); u32(out, 0); f32(out, 1.0F); u32(out, 0);
        out.put('\0');
        u32(out, static_cast<std::uint32_t>(matrix.columns));
        for (std::size_t i = 0; i < matrix.columns; ++i) out.put('\0');
        u32(out, static_cast<std::uint32_t>(matrix.rows));
        for (std::size_t i = 0; i < matrix.rows; ++i) out.put('\0');
        if (!out) return false;
    }
    {
        std::ifstream bundle_in(bundle, std::ios::binary);
        std::uint64_t bundle_hash = 14695981039346656037ULL;
        char byte = 0;
        while (bundle_in.get(byte)) {
            bundle_hash ^= static_cast<std::uint8_t>(byte);
            bundle_hash *= 1099511628211ULL;
        }
        std::ofstream out(manifest, std::ios::binary);
        out.write("Y85CSR1\0", 8);
        u32(out, 1); u32(out, static_cast<std::uint32_t>(matrix.rows));
        u32(out, static_cast<std::uint32_t>(matrix.columns));
        u32(out, static_cast<std::uint32_t>(matrix.nonzeros));
        u64(out, fingerprint(matrix)); u64(out, bundle_hash);
        f64(out, 8.0); f64(out, 0.01);
        if (!out) return false;
    }
    return true;
}
}

int main() {
    char bundle_path[] = "/tmp/ethosu-spmv-bundle-XXXXXX";
    char manifest_path[] = "/tmp/ethosu-spmv-manifest-XXXXXX";
    const int bundle_fd = ::mkstemp(bundle_path);
    const int manifest_fd = ::mkstemp(manifest_path);
    if (bundle_fd < 0 || manifest_fd < 0) return 1;
    ::close(bundle_fd); ::close(manifest_fd);

    const std::size_t offsets[] = {0, 2, 4};
    const std::uint32_t columns[] = {0, 1, 0, 1};
    const double values[] = {2.0, 1.0, 1.0, 3.0};
    const double input[] = {0.04, 0.05};
    double output[] = {-7.0, -7.0};
    const CsrMatrixView matrix{offsets, columns, values, 2, 2, 4};
    if (!write_fixture(bundle_path, manifest_path, matrix)) return 2;

    int result = 0;
    try {
        nvlink::broker::EthosU85SparseSpmvExecutor executor(
            bundle_path, manifest_path, "/dev/null");
        if (executor.available()) result = 3;
        if (executor.execute(matrix, input, 2, output, 2, 0.005, 1024, nullptr)
                != NpuSpmvStatus::numeric_error) result = 4;
        if (executor.execute(matrix, input, 2, output, 2, 0.02, 41, nullptr)
                != NpuSpmvStatus::resource_limit) result = 5;
        if (executor.execute(matrix, input, 2, output, 2, 0.02, 1024, nullptr)
                != NpuSpmvStatus::unavailable) result = 6;
        const double saturated_input[] = {8.0, 0.05};
        if (executor.execute(matrix, saturated_input, 2, output, 2, 0.02, 1024, nullptr)
                != NpuSpmvStatus::numeric_error) result = 9;
        std::atomic_bool cancelled{true};
        if (executor.execute(matrix, input, 2, output, 2, 0.02, 1024, &cancelled)
                != NpuSpmvStatus::cancelled) result = 10;
        double altered_values[] = {2.0, 1.0, 1.0, 4.0};
        const CsrMatrixView altered{offsets, columns, altered_values, 2, 2, 4};
        if (executor.execute(altered, input, 2, output, 2, 0.02, 1024, nullptr)
                != NpuSpmvStatus::invalid_structure) result = 7;
        if (output[0] != -7.0 || output[1] != -7.0) result = 8;
    } catch (...) { result = 9; }

    ::unlink(bundle_path); ::unlink(manifest_path);
    if (result != 0) std::cerr << "Ethos-U sparse SpMV test failed: " << result << "\n";
    else std::cout << "Ethos-U sparse SpMV adapter conformance passed (no device required)\n";
    return result;
}
