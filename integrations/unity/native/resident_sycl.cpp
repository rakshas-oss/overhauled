// SPDX-License-Identifier: MIT
#include "resident.h"
#include "resident_device.h"

#if defined(OVERHAULED_HAS_SYCL)
#include "sycl_backend.h"

#include <array>
#include <utility>

namespace oh_unity {
namespace {

class SyclDevice final : public ResidentDevice {
public:
    SyclDevice(std::unique_ptr<mf::SyclBackend> backend, uint32_t count)
        : backend_(std::move(backend)), count_(count) {}

    bool allocate() noexcept {
        for (auto& buffer : buffers_) {
            buffer = backend_->allocate(count_ * sizeof(double));
            if (!buffer) return false;
        }
        return true;
    }

    mf::Status upload(uint32_t slot, const double* data, uint32_t count) noexcept override {
        return buffers_[slot]->write(data, count * sizeof(double));
    }
    mf::Status download(uint32_t slot, double* data, uint32_t count) noexcept override {
        return buffers_[slot]->read(data, count * sizeof(double));
    }
    mf::Status add(uint32_t lhs, uint32_t rhs, uint32_t output) noexcept override {
        const mf::BufferView inputs[] = {buffers_[lhs]->view(), buffers_[rhs]->view()};
        auto out = buffers_[output]->view();
        const std::size_t dimensions[] = {count_};
        mf::Invocation invocation;
        invocation.operation = mf::Operation::vector_add;
        invocation.scalar_type = mf::ScalarType::f64;
        invocation.inputs = inputs;
        invocation.input_count = 2;
        invocation.output = &out;
        invocation.dimensions = dimensions;
        invocation.dimension_count = 1;
        const auto status = backend_->execute(invocation);
        if (status != mf::Status::ok) return status;
        return buffers_[output]->validate_finite();
    }

private:
    std::unique_ptr<mf::SyclBackend> backend_;
    uint32_t count_;
    std::array<std::unique_ptr<mf::SyclBuffer>, OH_UNITY_RESIDENT_SLOTS> buffers_;
};
}

mf::Status device_count(uint32_t& count) noexcept {
    count = static_cast<uint32_t>(mf::SyclBackend::device_count());
    return mf::Status::ok;
}

std::unique_ptr<ResidentDevice> create_device(int32_t ordinal, uint32_t count,
    mf::Status& status) noexcept {
    status = mf::Status::backend_unavailable;
    try {
        auto backend = mf::SyclBackend::create(ordinal, status);
        // The existing SYCL placement API may return a fallback device.
        // The resident SDK requires the exact authorized local ordinal.
        if (!backend || status != mf::Status::ok || backend->device_ordinal() != ordinal) {
            status = mf::Status::backend_unavailable;
            return nullptr;
        }
        auto device = std::make_unique<SyclDevice>(std::move(backend), count);
        if (!device->allocate()) {
            status = mf::Status::backend_unavailable;
            return nullptr;
        }
        return device;
    } catch (...) {
        status = mf::Status::backend_unavailable;
        return nullptr;
    }
}
} // namespace oh_unity

#else

namespace oh_unity {
mf::Status device_count(uint32_t&) noexcept { return mf::Status::backend_unavailable; }
std::unique_ptr<ResidentDevice> create_device(int32_t, uint32_t,
    mf::Status& status) noexcept {
    status = mf::Status::backend_unavailable;
    return nullptr;
}
}

#endif
