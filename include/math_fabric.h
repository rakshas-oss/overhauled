// SPDX-License-Identifier: MIT
// Backend-neutral numerical API; the direct CPU kernels remain a reference path.
#pragma once

#include "multivariate_stats.h"

#include <cstddef>
#include <cstdint>

namespace nvlink::math_fabric {

enum class Status : std::uint8_t {
    ok = 0,
    invalid_argument,
    size_mismatch,
    shape_mismatch,
    numeric_overflow,
    backend_unavailable
};

struct ConstVectorView { const double* data{nullptr}; std::size_t size{0}; };
struct VectorView { double* data{nullptr}; std::size_t size{0}; };
struct ConstMatrixView {
    const double* data{nullptr};
    std::size_t rows{0};
    std::size_t columns{0};
    std::size_t stride{0};
};
struct MatrixView {
    double* data{nullptr};
    std::size_t rows{0};
    std::size_t columns{0};
    std::size_t stride{0};
};

// These descriptors are non-owning. lifetime_owner documents the object that
// keeps storage alive; native_handle is opaque to Math Fabric. No mapping,
// staging, allocation, or copy is implied by describing a buffer.
// SYCL is a distinct execution backend; vendor/device identity remains a runtime capability.
enum class BackendKind : std::uint8_t { cpu, cuda, sycl, tensorrt, qnn, ethos_u85, wasm, custom };
enum class Operation : std::uint8_t {
    vector_add, vector_subtract, hadamard, vector_scale, dot, norm_l2, matmul, custom
};
enum class ScalarType : std::uint8_t { f32, f64, i8, u8, i16, u16, i32, u32 };
enum class MemoryDomain : std::uint8_t {
    host, pinned_host, cuda_device, accelerator_device, wasm_linear_memory, shared
};

constexpr std::uint32_t operation_bit(Operation value) noexcept {
    return std::uint32_t{1} << static_cast<unsigned>(value);
}
constexpr std::uint32_t scalar_type_bit(ScalarType value) noexcept {
    return std::uint32_t{1} << static_cast<unsigned>(value);
}
constexpr std::uint32_t memory_domain_bit(MemoryDomain value) noexcept {
    return std::uint32_t{1} << static_cast<unsigned>(value);
}

struct BufferView {
    void* host_address{nullptr};
    std::uintptr_t native_handle{0};
    std::size_t bytes{0};
    std::size_t alignment{0}; // Guaranteed alignment; zero means unknown.
    MemoryDomain domain{MemoryDomain::host};
    int device_ordinal{-1};
    const void* lifetime_owner{nullptr};
};

struct BackendDescriptor {
    BackendKind kind{BackendKind::custom};
    std::uint32_t operations{0};
    std::uint32_t scalar_types{0};
    std::uint32_t memory_domains{0};
    std::size_t minimum_alignment{1};
    bool strided_tensors{false};
    bool asynchronous_execution{false};
    bool peer_memory{false};
    bool mixed_memory_domains{false};
};

struct Invocation {
    Operation operation{Operation::custom};
    ScalarType scalar_type{ScalarType::f64};
    const BufferView* inputs{nullptr};
    std::size_t input_count{0};
    BufferView* output{nullptr};
    const std::size_t* dimensions{nullptr};
    std::size_t dimension_count{0};
    const void* parameters{nullptr};
    std::size_t parameter_bytes{0};
};

class Backend {
public:
    virtual ~Backend() = default;
    virtual BackendDescriptor descriptor() const noexcept = 0;
    // The backend owns execution semantics and any device-specific queueing.
    // It must honor the supplied buffer domains and lifetime contract.
    virtual Status execute(const Invocation& invocation) noexcept = 0;
};

struct BackendRequest {
    Operation operation{Operation::custom};
    ScalarType scalar_type{ScalarType::f64};
    std::uint32_t required_memory_domains{memory_domain_bit(MemoryDomain::host)};
    std::size_t provided_alignment{0};
    bool needs_strides{false};
    bool needs_async{false};
    bool needs_peer_memory{false};
    bool needs_mixed_memory_domains{false};
    bool prefer_kind{false};
    bool require_preferred_kind{false};
    BackendKind preferred_kind{BackendKind::custom};
};

// Selects an already-created backend. The registry is caller-owned and
// allocation-free; selection never creates a backend or migrates/copies data.
Status select_backend(Backend* const* backends, std::size_t backend_count,
                      const BackendRequest& request, Backend*& selected) noexcept;

// A prepared matrix plan validates all shapes, strides, input values and output
// overlap once. It is immutable after preparation and may be shared by workers;
// callers must submit disjoint output tiles and keep all buffers alive.
struct MatrixTile {
    std::size_t row_begin{0};
    std::size_t row_end{0};
    std::size_t column_begin{0};
    std::size_t column_end{0};
};
struct MatmulPlan {
    ConstMatrixView lhs{};
    ConstMatrixView rhs{};
    MatrixView output{};
    Status status{Status::invalid_argument};
};
Status prepare_matmul(ConstMatrixView lhs, ConstMatrixView rhs,
                      MatrixView output, MatmulPlan& plan) noexcept;
Status matmul_tile(const MatmulPlan& plan, MatrixTile tile) noexcept;

// Direct CPU reference operations. Allocation-free; exact in-place vector
// aliases are supported and partial overlap is rejected.
Status add(ConstVectorView lhs, ConstVectorView rhs, VectorView output) noexcept;
Status subtract(ConstVectorView lhs, ConstVectorView rhs, VectorView output) noexcept;
Status hadamard(ConstVectorView lhs, ConstVectorView rhs, VectorView output) noexcept;
Status scale(ConstVectorView input, double factor, VectorView output) noexcept;
Status dot(ConstVectorView lhs, ConstVectorView rhs, double& result) noexcept;
Status norm_l2(ConstVectorView input, double& result) noexcept;
Status matmul(ConstMatrixView lhs, ConstMatrixView rhs, MatrixView output) noexcept;

using stream_stats::MultivariateAccumulator;
using stream_stats::MultivariateSummary;
using stream_stats::kMaxDimensions;

} // namespace nvlink::math_fabric
