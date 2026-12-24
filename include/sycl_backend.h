// SPDX-License-Identifier: MIT
#pragma once

#include "math_fabric.h"

#include <cstddef>
#include <memory>

#if defined(OVERHAULED_HAS_SYCL)

namespace nvlink::math_fabric {

namespace detail { struct SyclState; }

// YuKKi-OS may pass policy hints into the local backend. SYCL core does not
// standardize NUMA-node affinity, so NUMA intent is never reported as honored
// by this portable adapter.
enum class PlacementOutcome : std::uint8_t { honored, fallback, rejected };

struct SyclPlacementRequest {
    int preferred_device_ordinal{-1}; // -1 means no preference
    int preferred_numa_node{-1};      // YuKKi-OS topology ID; advisory only
    bool require_numa_node{false};    // fail closed when NUMA cannot be verified
    std::uint64_t minimum_total_device_memory_bytes{0};
};

struct SyclPlacementResult {
    PlacementOutcome device_preference{PlacementOutcome::fallback};
    PlacementOutcome numa_placement{PlacementOutcome::fallback};
    int selected_device_ordinal{-1};
    std::uint64_t selected_device_total_memory_bytes{0};
};

// Owns device USM allocated in the backend's SYCL context. The allocation must
// outlive every Invocation that references view(); write/read are explicit
// transfer operations intended for setup, validation and result retrieval.
class SyclBuffer final {
public:
    ~SyclBuffer();
    SyclBuffer(SyclBuffer&&) = delete;
    SyclBuffer& operator=(SyclBuffer&&) = delete;
    SyclBuffer(const SyclBuffer&) = delete;
    SyclBuffer& operator=(const SyclBuffer&) = delete;

    BufferView view() noexcept;
    Status write(const void* source, std::size_t bytes) noexcept;
    Status read(void* destination, std::size_t bytes) noexcept;
    // Explicit opt-in numerical validation; transfers only a scalar flag.
    Status validate_finite() noexcept;
    std::size_t size_bytes() const noexcept;

private:
    friend class SyclBackend;
    SyclBuffer(std::shared_ptr<detail::SyclState> state, std::size_t bytes);
    std::shared_ptr<detail::SyclState> state_;
    double* data_{nullptr};
    std::size_t bytes_{0};
};

// Optional DPC++/SYCL adapter. Device ordinals follow the filtered enumeration
// of supported SYCL GPU devices and are local to this process. It deliberately exposes no
// vendor-specific device assumptions or implicit host/device copies.
class SyclBackend final : public Backend {
public:
    static std::unique_ptr<SyclBackend> create(int device_ordinal,
                                                Status& status) noexcept;
    static std::unique_ptr<SyclBackend> create_for_placement(
        const SyclPlacementRequest& request, SyclPlacementResult& result,
        Status& status) noexcept;
    static int device_count() noexcept;

    ~SyclBackend() override;
    SyclBackend(SyclBackend&&) noexcept;
    SyclBackend& operator=(SyclBackend&&) noexcept;
    SyclBackend(const SyclBackend&) = delete;
    SyclBackend& operator=(const SyclBackend&) = delete;

    BackendDescriptor descriptor() const noexcept override;
    Status execute(const Invocation& invocation) noexcept override;
    std::unique_ptr<SyclBuffer> allocate(std::size_t bytes) noexcept;
    int device_ordinal() const noexcept;

private:
    explicit SyclBackend(std::shared_ptr<detail::SyclState> state);
    std::shared_ptr<detail::SyclState> state_;
};

} // namespace nvlink::math_fabric

#endif // OVERHAULED_HAS_SYCL
