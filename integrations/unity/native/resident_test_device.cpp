// SPDX-License-Identifier: MIT
// Test-only deterministic host implementation; NEVER linked into the plugin.
#include "resident.h"
#include "resident_device.h"

#include <algorithm>
#include <array>
#include <vector>

namespace oh_unity {
namespace {
class TestDevice final : public ResidentDevice {
public:
    explicit TestDevice(uint32_t count) {
        for (auto& buffer : buffers_) buffer.resize(count);
    }
    mf::Status upload(uint32_t slot, const double* data, uint32_t count) noexcept override {
        std::copy_n(data, count, buffers_[slot].begin());
        return mf::Status::ok;
    }
    mf::Status download(uint32_t slot, double* data, uint32_t count) noexcept override {
        std::copy_n(buffers_[slot].begin(), count, data);
        return mf::Status::ok;
    }
    mf::Status add(uint32_t a, uint32_t b, uint32_t out) noexcept override {
        return mf::add({buffers_[a].data(), buffers_[a].size()},
                       {buffers_[b].data(), buffers_[b].size()},
                       {buffers_[out].data(), buffers_[out].size()});
    }
private:
    std::array<std::vector<double>, OH_UNITY_RESIDENT_SLOTS> buffers_;
};
}
mf::Status device_count(uint32_t& count) noexcept { count = 1; return mf::Status::ok; }
std::unique_ptr<ResidentDevice> create_device(int32_t ordinal, uint32_t count,
    mf::Status& status) noexcept {
    status = mf::Status::backend_unavailable;
    if (ordinal != 0) return {};
    try {
        auto result = std::make_unique<TestDevice>(count);
        status = mf::Status::ok;
        return result;
    } catch (...) { return {}; }
}
}
