// SPDX-License-Identifier: MIT
#include "bridge.h"
#include "math_fabric.h"

namespace mf = nvlink::math_fabric;
namespace {
constexpr uint32_t invalid = static_cast<uint32_t>(mf::Status::invalid_argument);
bool valid(const double* lhs, const double* rhs, const double* out, uint32_t n) noexcept {
    return lhs && rhs && out && n > 0 && n <= OH_UNITY_MAX_ELEMENTS;
}
bool overlaps(const double* input, uint32_t n, const double* output, uint32_t m) noexcept {
    const auto a = reinterpret_cast<std::uintptr_t>(input);
    const auto b = reinterpret_cast<std::uintptr_t>(output);
    return a <= b ? b - a < n * sizeof(double) : a - b < m * sizeof(double);
}
}
extern "C" uint32_t oh_unity_abi_version(void) noexcept { return 1; }

extern "C" uint32_t oh_unity_dot(const double* lhs, const double* rhs,
    uint32_t count, double* result) noexcept {
    if (!valid(lhs, rhs, result, count) || overlaps(lhs, count, result, 1) ||
        overlaps(rhs, count, result, 1)) return invalid;
    return static_cast<uint32_t>(mf::dot({lhs, count}, {rhs, count}, *result));
}

extern "C" uint32_t oh_unity_add(const double* lhs, const double* rhs,
    double* output, uint32_t count) noexcept {
    if (!valid(lhs, rhs, output, count) || overlaps(lhs, count, output, count) ||
        overlaps(rhs, count, output, count)) return invalid;
    return static_cast<uint32_t>(mf::add({lhs, count}, {rhs, count}, {output, count}));
}
