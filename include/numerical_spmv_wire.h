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

enum class WireStatus { ok, malformed, invalid_matrix, numeric_failure, resource_failure };

// Decode a bounded YSP1 request, execute the existing CPU CSR SpMV primitive,
// and produce an identity- and request-digest-bound response. No resource is
// persisted between requests. output is unchanged on any failure.
// Authentication is provided by the dedicated TLS listener, not this codec.
WireStatus execute_spmv_frame(const std::uint8_t* bytes, std::size_t size,
                              std::vector<std::uint8_t>& output);

} // namespace nvlink::math_fabric::numerical
