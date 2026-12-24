// SPDX-License-Identifier: MIT
#pragma once
#include "bridge.h"

#define OH_UNITY_RESIDENT_SLOTS 4u
#define OH_UNITY_RESIDENT_MAX_SESSIONS 4u
#define OH_UNITY_RESIDENT_BUSY 6u
#define OH_UNITY_RESIDENT_STALE 7u
#define OH_UNITY_RESIDENT_LIMIT 8u

#ifdef __cplusplus
extern "C" {
#define OH_UNITY_RESIDENT_NOEXCEPT noexcept
#else
#define OH_UNITY_RESIDENT_NOEXCEPT
#endif

// Independent v1 resident ABI. Status 0..5 matches Math Fabric; 6 busy,
// 7 stale token/ticket, 8 capacity exhausted. Device ordinals are SYCL-local.
// No implicit CPU fallback, graphics interop or exposed device address.
OH_UNITY_EXPORT uint32_t oh_unity_resident_abi_version(void) OH_UNITY_RESIDENT_NOEXCEPT;
OH_UNITY_EXPORT uint32_t oh_unity_resident_device_count(uint32_t* count) OH_UNITY_RESIDENT_NOEXCEPT;
OH_UNITY_EXPORT uint32_t oh_unity_resident_create(int32_t ordinal, uint32_t count,
    uint64_t* session) OH_UNITY_RESIDENT_NOEXCEPT;
// Upload/download are synchronous, exact-length host transfers; host pointers
// are borrowed only for the call. If download fails, discard the destination.
OH_UNITY_EXPORT uint32_t oh_unity_resident_upload(uint64_t session, uint32_t slot,
    const double* values, uint32_t count) OH_UNITY_RESIDENT_NOEXCEPT;
OH_UNITY_EXPORT uint32_t oh_unity_resident_download(uint64_t session, uint32_t slot,
    double* values, uint32_t count) OH_UNITY_RESIDENT_NOEXCEPT;
// One outstanding operation per session. Output slot must be distinct.
// Successful submit invalidates old output until successful completion.
OH_UNITY_EXPORT uint32_t oh_unity_resident_submit_add(uint64_t session, uint32_t lhs,
    uint32_t rhs, uint32_t output, uint64_t* ticket) OH_UNITY_RESIDENT_NOEXCEPT;
// Nonblocking poll; on terminal result, consumes the ticket exactly once.
// operation_status is authoritative only when complete is one.
OH_UNITY_EXPORT uint32_t oh_unity_resident_poll(uint64_t session, uint64_t ticket,
    uint32_t* complete, uint32_t* operation_status) OH_UNITY_RESIDENT_NOEXCEPT;
// Close drains outstanding work before releasing device allocations. May
// block on the device; never close from a render-critical path.
OH_UNITY_EXPORT uint32_t oh_unity_resident_close(uint64_t session) OH_UNITY_RESIDENT_NOEXCEPT;

#ifdef __cplusplus
}
#endif
#undef OH_UNITY_RESIDENT_NOEXCEPT
