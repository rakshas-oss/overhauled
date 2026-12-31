// SPDX-License-Identifier: MIT
#include "numerical_spmv_wire.h"
#include "sparse_eigen_cuda.h"
#include <openssl/evp.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <vector>

using namespace nvlink::math_fabric::numerical;
namespace {
void put(std::vector<std::uint8_t>& out, std::uint64_t value, int bytes) {
    for (int shift = (bytes - 1) * 8; shift >= 0; shift -= 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}
void put_f64(std::vector<std::uint8_t>& out, double value) {
    std::uint64_t bits;
    std::memcpy(&bits, &value, 8);
    put(out, bits, 8);
}
std::vector<std::uint8_t> fixture() {
    std::vector<std::uint8_t> wire{'Y','S','P','1',1,0,0,0};
    wire.insert(wire.end(), 16, 0x11);
    wire.insert(wire.end(), 32, 0x22);
    put(wire, 3, 4); put(wire, 1, 2); put(wire, 0, 2);
    put(wire, 3, 4); put(wire, 1, 4); put(wire, 2, 4); put(wire, 3, 4);
    for (auto v : {0, 2, 3, 0, 2, 1}) put(wire, v, 4);
    for (double v : {2.0, -1.0, 3.0, 4.0, 5.0, 6.0}) put_f64(wire, v);
    return wire;
}
bool rejected(const std::vector<std::uint8_t>& wire) {
    std::vector<std::uint8_t> output{42};
    return execute_spmv_frame(wire.data(), wire.size(), output) != WireStatus::ok &&
           output == std::vector<std::uint8_t>{42};
}
} // namespace

int main() {
    auto wire = fixture();
    std::vector<std::uint8_t> out;
    if (execute_spmv_frame(wire.data(), wire.size(), out) != WireStatus::ok) return 1;
    auto expected = std::vector<std::uint8_t>(wire.begin(), wire.begin() + kHeaderBytes);
    expected[4] = 2;
    std::array<unsigned char, 32> digest{};
    unsigned int size = 0;
    if (EVP_Digest(wire.data(), wire.size(), digest.data(), &size, EVP_sha256(), nullptr) != 1 ||
        size != 32) return 2;
    const std::array<unsigned char, 32> golden{
        0xf5,0x00,0xe6,0x6f,0xb8,0x93,0xd2,0xab,0x1e,0xc9,0x4c,0x5a,0xf5,0xff,0x3b,0xd6,
        0xde,0x11,0x93,0x57,0xb1,0x2e,0x69,0x4f,0xcf,0x42,0x76,0xb1,0x07,0x23,0x91,0x24};
    if (digest != golden) return 10;
    expected.insert(expected.end(), digest.begin(), digest.end());
    put_f64(expected, 2.0); put_f64(expected, 15.0);
    if (out != expected || !qualify_backend(SpmvBackend::cpu)) return 3;
    // The same wire shard runs on the actual CUDA primitive or fails closed.
    std::vector<std::uint8_t> accelerated{42};
    if (nvlink::math_fabric::sparse::cuda_spmv_available()) {
        if (!qualify_backend(SpmvBackend::cuda_fp64) ||
            execute_spmv_frame(wire.data(), wire.size(), accelerated, SpmvBackend::cuda_fp64)
                != WireStatus::ok || accelerated != expected) return 11;
        std::cout << "CUDA FP64 wire parity passed\n";
    } else {
        if (qualify_backend(SpmvBackend::cuda_fp64) ||
            execute_spmv_frame(wire.data(), wire.size(), accelerated, SpmvBackend::cuda_fp64)
                != WireStatus::backend_unavailable ||
            accelerated != std::vector<std::uint8_t>{42}) return 12;
        std::cout << "CUDA unavailable; strict profile rejected without CPU fallback\n";
    }
    auto invalid = wire;
    invalid.pop_back();
    if (!rejected(invalid)) return 4;
    invalid = wire; invalid.push_back(0);
    if (!rejected(invalid)) return 5;
    invalid = wire; invalid[7] = 1;
    if (!rejected(invalid)) return 6;
    invalid = wire; invalid[79] = 255;
    if (!rejected(invalid)) return 7;
    invalid = wire; invalid[99] = 0; // duplicate first row column
    if (!rejected(invalid)) return 8;
    invalid = wire; invalid.resize(invalid.size() - 8);
    put_f64(invalid, std::numeric_limits<double>::infinity());
    if (!rejected(invalid)) return 9;
    std::cout << "YSP1 codec reference SpMV and rejection vectors passed\n";
    return 0;
}
