// SPDX-License-Identifier: MIT
// Experimental ABI. Not yet installed as a supported runtime interface.
#ifndef OVERHAULED_RUST_CORE_H
#define OVERHAULED_RUST_CORE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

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

// Opaque broker-owned budget; acquire/release pairs follow completion lifetime.
typedef struct OhCoreBudget OhCoreBudget;
OhCoreBudget* overhauled_core_budget_new_v1(size_t requests, size_t bytes);
void overhauled_core_budget_drop_v1(OhCoreBudget* budget);
bool overhauled_core_budget_acquire_v1(const OhCoreBudget* budget, size_t bytes);
void overhauled_core_budget_release_v1(const OhCoreBudget* budget, size_t bytes);

// Host memory only: inputs must be initialized; output must be writable.
uint8_t overhauled_core_binary_v1(uint8_t op, const double* lhs, size_t lhs_len,
    const double* rhs, size_t rhs_len, double* out, size_t out_len);
uint8_t overhauled_core_scale_v1(const double* input, size_t len, double factor,
    double* out, size_t out_len);
uint8_t overhauled_core_norm_v1(const double* input, size_t len, double* result);

typedef struct OhCoreNxrFields {
    uint64_t seq_id;
    double vector[6];
    double divergence;
    float fluidity, drag;
} OhCoreNxrFields;
uint32_t overhauled_core_nxr_decode_v1(const uint8_t* body, size_t len,
    size_t max_payload, OhCoreNxrFields* out);
uint32_t overhauled_core_nxr_header_v1(const OhCoreNxrFields* fields, size_t len,
    size_t max_payload, uint8_t* out);

// Fixed interop layout for the native accumulator's pre-existing pair state.
typedef struct OhCorePair {
    uint64_t count;
    double mean_x, mean_y, co_moment, m2_x, m2_y;
} OhCorePair;
// Array extents: pairs/counts/covariance/correlation = 1024; values = 32.
bool overhauled_core_stats_observe_v1(size_t dimensions, void* pairs,
    const double* values, uint32_t mask);
bool overhauled_core_stats_merge_v1(size_t dimensions, void* target,
    size_t other_dimensions, const void* other);
void overhauled_core_stats_snapshot_v1(size_t dimensions, const void* pairs,
    uint64_t* counts, double* covariance, double* correlation);

typedef struct OhCoreCsrView {
    const size_t* offsets;
    const uint32_t* indices;
    const double* values;
    size_t rows, columns, nonzeros;
} OhCoreCsrView;
uint8_t overhauled_core_validate_csr_v1(OhCoreCsrView view, bool symmetric, double tolerance);

typedef struct OhCoreMedFields {
    uint64_t sequence_number, timestamp_ns;
    uint32_t sample_rate, width, height, channels;
    uint8_t media_type, flags;
} OhCoreMedFields;
typedef struct OhCoreMedView {
    OhCoreMedFields fields;
    OhCoreSpan codec, stream_id, payload;
} OhCoreMedView;
typedef struct OhCoreMedHeader {
    uint8_t prefix[9], stream_length[2], suffix[37];
} OhCoreMedHeader;
uint32_t overhauled_core_med_decode_v1(const uint8_t* data, size_t len, size_t max_payload,
    size_t max_string, OhCoreMedView* out);
uint32_t overhauled_core_med_header_v1(const OhCoreMedFields* fields, size_t codec_len,
    size_t stream_len, size_t payload_len, size_t max_payload, size_t max_string,
    OhCoreMedHeader* out);

typedef struct OhCoreRtpView {
    OhCoreSpan extension, payload;
    uint32_t csrc[15], timestamp, ssrc;
    uint16_t sequence, extension_profile;
    uint8_t marker, payload_type, csrc_count, has_extension, padding;
} OhCoreRtpView;
typedef struct OhCoreYkrfView {
    OhCoreSpan payload;
    uint32_t offset, length;
} OhCoreYkrfView;
uint32_t overhauled_core_rtp_decode_v1(const uint8_t* data, size_t len,
    size_t max_datagram, OhCoreRtpView* out);
uint32_t overhauled_core_ykrf_decode_v1(const uint8_t* data, size_t len, OhCoreYkrfView* out);
uint32_t overhauled_core_ykrf_header_v1(uint32_t offset, uint32_t length,
    size_t payload_len, uint8_t* out);

typedef struct OhCoreJacobiResult {
    double eigenvalue;
    size_t index;
    bool ok;
} OhCoreJacobiResult;
// Matrix is initialized; vectors may be uninitialized. Both n*n, exclusive.
OhCoreJacobiResult overhauled_core_jacobi_v1(double* matrix, double* vectors, size_t n);

typedef struct OhCoreLanczosBuffers {
    double* basis;
    double* work;
    double* alpha;
    double* beta;
    double* tridiagonal;
    double* eigenvectors;
    double* output;
} OhCoreLanczosBuffers;
typedef struct OhCoreLanczosOutcome {
    double eigenvalue, residual_norm;
    size_t iterations;
    bool converged;
    uint8_t status;
} OhCoreLanczosOutcome;
typedef double (*OhCoreLanczosDot)(const double*, const double*, size_t);
typedef uint8_t (*OhCoreLanczosSpmv)(const void*, const double*, size_t, double*);
// Validated symmetric matrix context; exclusive caller-owned scratch ranges.
// Callbacks are synchronous. SpMV success initializes every output element.
OhCoreLanczosOutcome overhauled_core_lanczos_v1(OhCoreLanczosBuffers buffers,
    size_t rows, size_t max_iterations, double tolerance, uint64_t seed,
    const void* context, OhCoreLanczosDot dot, OhCoreLanczosSpmv spmv);

size_t overhauled_core_select_domain_v1(const uint32_t* nodes, size_t count,
    uint64_t key, bool has_preferred, uint32_t preferred);

#ifdef __cplusplus
}
#endif
#endif
