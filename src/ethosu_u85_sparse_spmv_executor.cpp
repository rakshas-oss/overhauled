// SPDX-License-Identifier: MIT
#include "ethosu_u85_sparse_spmv_executor.h"

#include "ethosu_u85_drm_executor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace nvlink::broker {
namespace {
using namespace nvlink::math_fabric::sparse;
constexpr char kManifestMagic[8] = {'Y','8','5','C','S','R','1','\0'};

std::uint32_t read_u32(std::istream& in) {
    unsigned char b[4]{};
    if (!in.read(reinterpret_cast<char*>(b), 4)) throw 1;
    return std::uint32_t(b[0]) | (std::uint32_t(b[1]) << 8) |
           (std::uint32_t(b[2]) << 16) | (std::uint32_t(b[3]) << 24);
}
std::uint64_t read_u64(std::istream& in) {
    unsigned char b[8]{};
    if (!in.read(reinterpret_cast<char*>(b), 8)) throw 1;
    std::uint64_t v = 0;
    for (unsigned i = 0; i < 8; ++i) v |= std::uint64_t(b[i]) << (8U * i);
    return v;
}
struct Manifest {
    std::uint32_t rows = 0, columns = 0, nonzeros = 0;
    std::uint64_t matrix_fingerprint = 0, bundle_fingerprint = 0;
    double max_abs_input = 0.0;
    double calibration_error = 0.0;
};
Manifest load_manifest(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    char magic[8]{};
    if (!in || !in.read(magic, 8) || std::memcmp(magic, kManifestMagic, 8) != 0)
        throw std::runtime_error("invalid Ethos-U CSR manifest magic");
    if (read_u32(in) != 1) throw std::runtime_error("unsupported Ethos-U CSR manifest version");
    Manifest m;
    m.rows = read_u32(in); m.columns = read_u32(in); m.nonzeros = read_u32(in);
    m.matrix_fingerprint = read_u64(in);
    m.bundle_fingerprint = read_u64(in);
    std::uint64_t bits = read_u64(in);
    std::memcpy(&m.max_abs_input, &bits, sizeof(bits));
    bits = read_u64(in);
    std::memcpy(&m.calibration_error, &bits, sizeof(bits));
    char extra;
    if (in.read(&extra, 1) || !m.rows || !m.columns ||
        m.rows > kMaxSparseRows || m.columns > kMaxSparseRows ||
        m.nonzeros == 0 || m.nonzeros > kMaxSparseNonzeros ||
        !std::isfinite(m.max_abs_input) || m.max_abs_input <= 0.0 ||
        !std::isfinite(m.calibration_error) || m.calibration_error < 0.0 ||
        m.calibration_error >= 1.0)
        throw std::runtime_error("invalid Ethos-U CSR manifest bounds");
    return m;
}
std::uint64_t file_fingerprint(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read Ethos-U bundle for manifest binding");
    std::uint64_t h = 14695981039346656037ULL;
    char buffer[8192];
    while (in) {
        in.read(buffer, sizeof(buffer));
        const auto count = in.gcount();
        for (std::streamsize i = 0; i < count; ++i) {
            h ^= static_cast<std::uint8_t>(buffer[i]);
            h *= 1099511628211ULL;
        }
    }
    return h;
}
void hash_byte(std::uint64_t& h, std::uint8_t b) noexcept {
    h ^= b; h *= 1099511628211ULL;
}
template<class T> void hash_le(std::uint64_t& h, T value) noexcept {
    for (std::size_t i = 0; i < sizeof(T); ++i)
        hash_byte(h, static_cast<std::uint8_t>(
            (static_cast<std::uint64_t>(value) >> (8U * i)) & 0xffU));
}
std::uint64_t matrix_fingerprint(CsrMatrixView m) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    hash_le(h, static_cast<std::uint64_t>(m.rows));
    hash_le(h, static_cast<std::uint64_t>(m.columns));
    hash_le(h, static_cast<std::uint64_t>(m.nonzeros));
    for (std::size_t i = 0; i <= m.rows; ++i)
        hash_le(h, static_cast<std::uint64_t>(m.row_offsets[i]));
    for (std::size_t i = 0; i < m.nonzeros; ++i)
        hash_le(h, m.column_indices[i]);
    for (std::size_t i = 0; i < m.nonzeros; ++i) {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &m.values[i], sizeof(bits));
        hash_le(h, bits);
    }
    return h;
}
} // namespace

struct EthosU85SparseSpmvExecutor::Impl {
    Manifest manifest;
    EthosU85DrmExecutor device;
    std::mutex mutex;
    std::vector<double> input_scratch;
    Impl(const std::string& bundle, const std::string& sidecar, const std::string& path,
         std::size_t max_bundle_bytes)
        : manifest(load_manifest(sidecar)), device(bundle, path, max_bundle_bytes),
          input_scratch(manifest.columns) {
        if (file_fingerprint(bundle) != manifest.bundle_fingerprint)
            throw std::runtime_error("Ethos-U bundle does not match CSR sidecar");
        if (device.input_elements() != manifest.columns ||
            device.output_elements() != manifest.rows)
            throw std::runtime_error("Ethos-U bundle tensor shape does not match CSR manifest");
    }
};

EthosU85SparseSpmvExecutor::EthosU85SparseSpmvExecutor(
    const std::string& bundle_path, const std::string& manifest_path,
    const std::string& device_path, std::size_t max_bundle_bytes)
    : impl_(std::make_unique<Impl>(bundle_path, manifest_path, device_path,
                                   max_bundle_bytes)) {}
EthosU85SparseSpmvExecutor::~EthosU85SparseSpmvExecutor() = default;

bool EthosU85SparseSpmvExecutor::available() const noexcept {
    return impl_ && impl_->device.available();
}

NpuSpmvStatus EthosU85SparseSpmvExecutor::execute(
    CsrMatrixView matrix, const double* input, std::size_t input_size,
    double* output, std::size_t output_size, double max_relative_error,
    std::size_t max_workspace_bytes,
    const std::atomic_bool* cancellation) noexcept {
    if (!impl_ || !input || !output || !std::isfinite(max_relative_error) ||
        max_relative_error < 0.0 || max_relative_error >= 1.0)
        return NpuSpmvStatus::invalid_argument;
    if (validate_csr(matrix, false) != Status::ok)
        return NpuSpmvStatus::invalid_structure;
    const auto& m = impl_->manifest;
    if (matrix.rows != m.rows || matrix.columns != m.columns ||
        matrix.nonzeros != m.nonzeros || input_size != matrix.columns ||
        output_size != matrix.rows || matrix_fingerprint(matrix) != m.matrix_fingerprint)
        return NpuSpmvStatus::invalid_structure;
    if (max_relative_error < m.calibration_error)
        return NpuSpmvStatus::numeric_error;
    if (matrix.rows > std::numeric_limits<std::size_t>::max() / 2U ||
        matrix.columns > std::numeric_limits<std::size_t>::max() -
                             (2U * matrix.rows))
        return NpuSpmvStatus::resource_limit;
    const std::size_t host_elements = matrix.columns + matrix.rows;
    if (host_elements > std::numeric_limits<std::size_t>::max() / sizeof(double))
        return NpuSpmvStatus::resource_limit;
    const std::size_t host_bytes = host_elements * sizeof(double);
    const std::size_t bundle_bytes = impl_->device.bundle_memory_bytes();
    if (bundle_bytes == std::numeric_limits<std::size_t>::max() ||
        bundle_bytes > (std::numeric_limits<std::size_t>::max() - host_bytes) / 2U ||
        host_bytes + 2U * bundle_bytes > max_workspace_bytes)
        return NpuSpmvStatus::resource_limit;
    if (!available()) return NpuSpmvStatus::unavailable;

    const double scale = impl_->device.input_scale();
    const int zero = impl_->device.input_zero_point();
    for (std::size_t i = 0; i < input_size; ++i) {
        if (!std::isfinite(input[i]) || std::abs(input[i]) > m.max_abs_input)
            return NpuSpmvStatus::numeric_error;
        const double quantized = std::nearbyint(input[i] / scale) + zero;
        if (!std::isfinite(quantized) || quantized < -128.0 || quantized > 127.0)
            return NpuSpmvStatus::numeric_error;
    }
    if (cancellation && cancellation->load(std::memory_order_relaxed))
        return NpuSpmvStatus::cancelled;

    std::lock_guard<std::mutex> lock(impl_->mutex);
    try {
        std::copy(input, input + input_size, impl_->input_scratch.begin());
        auto result = impl_->device.run(impl_->input_scratch);
        if (result.size() != output_size) return NpuSpmvStatus::execution_error;
        for (double value : result)
            if (!std::isfinite(value)) return NpuSpmvStatus::numeric_error;
        if (cancellation && cancellation->load(std::memory_order_relaxed))
            return NpuSpmvStatus::cancelled;
        std::copy(result.begin(), result.end(), output);
        return NpuSpmvStatus::ok;
    } catch (...) {
        return NpuSpmvStatus::execution_error;
    }
}

} // namespace nvlink::broker
