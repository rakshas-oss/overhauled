// SPDX-License-Identifier: MIT
#pragma once

#include "math_fabric.h"

#include <cstddef>
#include <memory>

#if defined(OVERHAULED_HAS_SYCL)

namespace nvlink::math_fabric {

namespace detail { struct SyclState; }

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
    std::size_t size_bytes() const noexcept;

private:
    friend class SyclBackend;
    SyclBuffer(std::shared_ptr<detail::SyclState> state, std::size_t bytes);
    std::shared_ptr<detail::SyclState> state_;
    double* data_{nullptr};
    std::size_t bytes_{0};
};

// Optional DPC++/SYCL adapter. Device ordinals follow SYCL's all-device
// enumeration and are local to this process. It deliberately exposes no
// vendor-specific device assumptions or implicit host/device copies.
class SyclBackend final : public Backend {
public:
    static std::unique_ptr<SyclBackend> create(int device_ordinal,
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
