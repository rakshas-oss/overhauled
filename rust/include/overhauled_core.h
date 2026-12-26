// SPDX-License-Identifier: MIT
// Experimental ABI. Not yet installed as a supported runtime interface.
#ifndef OVERHAULED_RUST_CORE_H
#define OVERHAULED_RUST_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OhCoreSpan {
    const uint8_t* data;
    size_t len;
} OhCoreSpan;

enum {
    OH_CORE_DEVICE = 1u << 0,
    OH_CORE_WORKER = 1u << 1,
    OH_CORE_AFFINITY = 1u << 2,
    OH_CORE_NUMA = 1u << 3,
    OH_CORE_DEADLINE = 1u << 4,
    OH_CORE_PLACEMENT = 1u << 5,
    OH_CORE_PLACEMENT_NODE = 1u << 6
};

typedef struct OhCoreRequestView {
    OhCoreSpan task_id, source, destination, kind, payload, device_preference;
    uint64_t request_id, spatial_affinity_key, deadline_unix_ns, placement_max_bytes;
    uint32_t timeout_ms, preferred_numa_node, placement_numa_node, present;
    uint8_t priority, worker_class, placement_mode, reserved;
} OhCoreRequestView;

// Returns 0 on success. Output is untouched on rejection. Nonempty spans
// borrow the input; never free them or access them once input is invalidated.
// Input must be readable and immutable; out must be aligned, writable and
// non-overlapping. Neither pointer may be null. No allocation is transferred.
uint32_t overhauled_core_decode_request_v1(
    uint8_t version, const uint8_t* data, size_t len,
    size_t max_frame, size_t max_payload, size_t max_string,
    OhCoreRequestView* out);

#ifdef __cplusplus
}
#endif
#endif
