// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

#if defined(_WIN32)
#if defined(OH_UNITY_BUILD)
#define OH_UNITY_EXPORT __declspec(dllexport)
#else
#define OH_UNITY_EXPORT __declspec(dllimport)
#endif
#else
#define OH_UNITY_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#define OH_UNITY_NOEXCEPT noexcept
#else
#define OH_UNITY_NOEXCEPT
#endif

#define OH_UNITY_MAX_ELEMENTS 65536u
// All pointers must reference count doubles (result for dot references one).
// Output must be distinct from inputs. No pointer is retained.
// Return codes match Math Fabric Status (0 success, 1 invalid argument,
// 2 size mismatch, 3 shape mismatch, 4 numeric overflow, 5 unavailable).
OH_UNITY_EXPORT uint32_t oh_unity_abi_version(void) OH_UNITY_NOEXCEPT;
OH_UNITY_EXPORT uint32_t oh_unity_dot(const double* lhs, const double* rhs,
    uint32_t count, double* result) OH_UNITY_NOEXCEPT;
OH_UNITY_EXPORT uint32_t oh_unity_add(const double* lhs, const double* rhs,
    double* output, uint32_t count) OH_UNITY_NOEXCEPT;

#ifdef __cplusplus
}
#endif
#undef OH_UNITY_NOEXCEPT
