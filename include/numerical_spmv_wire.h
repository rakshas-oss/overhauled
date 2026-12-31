// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace nvlink::math_fabric::numerical {

constexpr std::size_t kHeaderBytes = 80;
constexpr std::size_t kRequestDigestBytes = 32;
constexpr std::size_t kMaxRows = 4096;
constexpr std::size_t kMaxNonzeros = 1000000;
constexpr std::size_t kMaxPartitions = 64;
constexpr std::uint32_t kMaxRound = 64;
constexpr std::size_t kMaxRequestBytes =
    kHeaderBytes + (kMaxRows + 1) * 4 + kMaxNonzeros * 12 + kMaxRows * 8;
constexpr std::size_t kMaxResponseBytes = kHeaderBytes + kRequestDigestBytes + kMaxRows * 8;

enum class WireStatus { ok, malformed, invalid_matrix, numeric_failure, resource_failure, backend_unavailable };

// The profile is fixed locally by the operator, never selected by network input.
enum class SpmvBackend { cpu, cuda_fp64 };
const char* backend_name(SpmvBackend backend) noexcept;
// Runs a bounded rectangular FP64 probe on the requested backend. An unavailable
// or broken CUDA device does not fall back to CPU.
bool qualify_backend(SpmvBackend backend) noexcept;

// Decode a bounded YSP1 request, execute the explicitly selected CSR SpMV primitive,
// and produce an identity- and request-digest-bound response. No resource is
// persisted between requests. output is unchanged on any failure.
// Authentication is provided by the dedicated TLS listener, not this codec.
WireStatus execute_spmv_frame(const std::uint8_t* bytes, std::size_t size,
                              std::vector<std::uint8_t>& output,
                              SpmvBackend backend = SpmvBackend::cpu);

} // namespace nvlink::math_fabric::numerical
