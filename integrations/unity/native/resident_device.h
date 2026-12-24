// SPDX-License-Identifier: MIT
#pragma once
#include "math_fabric.h"

#include <cstdint>
#include <memory>

namespace oh_unity {
namespace mf = nvlink::math_fabric;

// Internal transport boundary. Production uses device USM or fails closed;
// the host-only implementation is linked solely into the lifecycle test.
class ResidentDevice {
public:
    virtual ~ResidentDevice() = default;
    virtual mf::Status upload(std::uint32_t slot, const double* data,
                              std::uint32_t count) noexcept = 0;
    virtual mf::Status download(std::uint32_t slot, double* data,
                                std::uint32_t count) noexcept = 0;
    virtual mf::Status add(std::uint32_t lhs, std::uint32_t rhs,
                           std::uint32_t output) noexcept = 0;
};

mf::Status device_count(std::uint32_t& count) noexcept;
std::unique_ptr<ResidentDevice> create_device(std::int32_t ordinal,
    std::uint32_t count, mf::Status& status) noexcept;
}
