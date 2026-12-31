// SPDX-License-Identifier: MIT
#include "numerical_spmv_wire.h"
#include "sparse_eigen.h"
#include "sparse_eigen_cuda.h"

#include <openssl/evp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>

namespace nvlink::math_fabric::numerical {
namespace {
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559,
              "YSP1 requires IEEE-754 binary64");

std::uint32_t u32(const std::uint8_t* p) noexcept {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) |
           (std::uint32_t(p[2]) << 8) | std::uint32_t(p[3]);
}
std::uint16_t u16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>((std::uint16_t(p[0]) << 8) | p[1]);
}
double read_f64(const std::uint8_t* p) noexcept {
    std::uint64_t bits = 0;
    for (unsigned i = 0; i < 8; ++i) bits = (bits << 8) | p[i];
    double result;
    std::memcpy(&result, &bits, sizeof(result));
    return result;
}
void append_f64(std::vector<std::uint8_t>& out, double value) {
    std::uint64_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    for (int shift = 56; shift >= 0; shift -= 8)
        out.push_back(static_cast<std::uint8_t>(bits >> shift));
}
bool nonzero(const std::uint8_t* p, std::size_t n) noexcept {
    return std::any_of(p, p + n, [](std::uint8_t b) { return b != 0; });
}
WireStatus run_spmv(SpmvBackend backend, sparse::CsrMatrixView matrix,
                    const double* input, double* output) noexcept {
    switch (backend) {
    case SpmvBackend::cpu:
        return sparse::csr_spmv(matrix, input, matrix.columns, output, matrix.rows)
            == sparse::Status::ok ? WireStatus::ok : WireStatus::numeric_failure;
    case SpmvBackend::cuda_fp64:
        switch (sparse::csr_spmv_cuda(matrix, input, matrix.columns, output, matrix.rows)) {
        case sparse::CudaStatus::ok: return WireStatus::ok;
        case sparse::CudaStatus::unavailable: return WireStatus::backend_unavailable;
        case sparse::CudaStatus::resource_limit:
        case sparse::CudaStatus::runtime_error: return WireStatus::resource_failure;
        default: return WireStatus::numeric_failure;
        }
    }
    return WireStatus::backend_unavailable;
}
} // namespace

const char* backend_name(SpmvBackend backend) noexcept {
    switch (backend) {
    case SpmvBackend::cpu: return "cpu-fp64";
    case SpmvBackend::cuda_fp64: return "cuda-fp64";
    }
    return "unsupported";
}

bool qualify_backend(SpmvBackend backend) noexcept {
    // A rectangular shard with an empty row and signed binary64 operands.
    // Include a fractional value below FP32 precision to catch downcasting.
    const std::size_t offsets[] = {0, 2, 2, 3};
    const std::uint32_t indices[] = {0, 2, 1};
    const double values[] = {2.0, -1.0, 1.0 + 0x1p-40};
    const double input[] = {4.0, 1.0, 6.0, 8.0};
    double output[] = {-1.0, -1.0, -1.0};
    const sparse::CsrMatrixView matrix{offsets, indices, values, 3, 4, 3};
    return run_spmv(backend, matrix, input, output) == WireStatus::ok
        && output[0] == 2.0 && output[1] == 0.0 && output[2] == values[2];
}

WireStatus execute_spmv_frame(const std::uint8_t* bytes, std::size_t size,
                              std::vector<std::uint8_t>& output, SpmvBackend backend) {
    if (bytes == nullptr || size < kHeaderBytes || size > kMaxRequestBytes ||
        std::memcmp(bytes, "YSP1", 4) != 0 || bytes[4] != 1 ||
        bytes[5] || bytes[6] || bytes[7] || !nonzero(bytes + 8, 16) ||
        !nonzero(bytes + 24, 32) || u32(bytes + 56) > kMaxRound ||
        u16(bytes + 60) >= kMaxPartitions || u16(bytes + 62) != 0)
        return WireStatus::malformed;
    const std::size_t columns = u32(bytes + 64);
    const std::size_t first_row = u32(bytes + 68);
    const std::size_t rows = u32(bytes + 72);
    const std::size_t nnz = u32(bytes + 76);
    if (columns == 0 || columns > kMaxRows || rows == 0 ||
        first_row >= columns || rows > columns - first_row || nnz > kMaxNonzeros)
        return WireStatus::malformed;
    // All operands were capped before multiplication and allocation.
    const auto expected = kHeaderBytes + (rows + 1) * 4 + nnz * 12 + columns * 8;
    if (size != expected) return WireStatus::malformed;

    try {
        std::vector<std::size_t> offsets(rows + 1);
        std::vector<std::uint32_t> indices(nnz);
        std::vector<double> values(nnz), input(columns), result(rows);
        const auto* p = bytes + kHeaderBytes;
        for (auto& value : offsets) { value = u32(p); p += 4; }
        for (auto& value : indices) { value = u32(p); p += 4; }
        for (auto& value : values) { value = read_f64(p); p += 8; }
        for (auto& value : input) { value = read_f64(p); p += 8; }
        const sparse::CsrMatrixView matrix{offsets.data(), indices.data(), values.data(),
                                           rows, columns, nnz};
        if (sparse::validate_csr(matrix) != sparse::Status::ok)
            return WireStatus::invalid_matrix;
        if (!std::all_of(input.begin(), input.end(),
                         [](double value) { return std::isfinite(value); }))
            return WireStatus::malformed;
        const auto status = run_spmv(backend, matrix, input.data(), result.data());
        if (status != WireStatus::ok) return status;
        if (!std::all_of(result.begin(), result.end(),
                         [](double value) { return std::isfinite(value); }))
            return WireStatus::numeric_failure;
        std::array<unsigned char, 32> fingerprint{};
        unsigned int digest_size = 0;
        if (EVP_Digest(bytes, size, fingerprint.data(), &digest_size,
                       EVP_sha256(), nullptr) != 1 || digest_size != fingerprint.size())
            return WireStatus::resource_failure;
        std::vector<std::uint8_t> response;
        response.reserve(kHeaderBytes + kRequestDigestBytes + rows * 8);
        response.insert(response.end(), bytes, bytes + kHeaderBytes);
        response[4] = 2;
        response.insert(response.end(), fingerprint.begin(), fingerprint.end());
        for (auto value : result) append_f64(response, value);
        output.swap(response);
        return WireStatus::ok;
    } catch (const std::bad_alloc&) {
        return WireStatus::resource_failure;
    }
}
} // namespace nvlink::math_fabric::numerical
