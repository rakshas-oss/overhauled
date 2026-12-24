// SPDX-License-Identifier: MIT
#include "sycl_backend.h"

#include <sycl/sycl.hpp>

#include <algorithm>
#include <limits>
#include <new>
#include <utility>
#include <vector>

namespace nvlink::math_fabric {
namespace {
bool supports_math_fabric_fp64(const sycl::device& device) noexcept {
    return device.has(sycl::aspect::fp64)
        && device.has(sycl::aspect::usm_device_allocations);
}
} // namespace

namespace detail {
struct SyclState {
    sycl::device device;
    sycl::context context;
    sycl::queue queue;
    int ordinal;

    SyclState(sycl::device selected, int index)
        : device(std::move(selected)), context(device), queue(context, device),
          ordinal(index) {}
};
} // namespace detail

SyclBuffer::SyclBuffer(std::shared_ptr<detail::SyclState> state,
                       std::size_t bytes)
    : state_(std::move(state)), bytes_(bytes) {
    if (bytes_ != 0) {
        data_ = static_cast<double*>(sycl::aligned_alloc_device(
            alignof(double), bytes_, state_->device, state_->context));
        if (data_ == nullptr) throw std::bad_alloc();
    }
}

SyclBuffer::~SyclBuffer() {
    if (data_ != nullptr && state_) {
        try { sycl::free(data_, state_->context); } catch (...) {}
    }
}

BufferView SyclBuffer::view() noexcept {
    return {nullptr, reinterpret_cast<std::uintptr_t>(data_), bytes_,
            alignof(double), MemoryDomain::accelerator_device,
            state_ ? state_->ordinal : -1, this};
}

Status SyclBuffer::write(const void* source, std::size_t bytes) noexcept {
    if (!state_ || (bytes != 0 && source == nullptr) || bytes > bytes_)
        return Status::invalid_argument;
    try {
        if (bytes != 0) state_->queue.memcpy(data_, source, bytes).wait_and_throw();
        return Status::ok;
    } catch (...) {
        return Status::backend_unavailable;
    }
}

Status SyclBuffer::read(void* destination, std::size_t bytes) noexcept {
    if (!state_ || (bytes != 0 && destination == nullptr) || bytes > bytes_)
        return Status::invalid_argument;
    try {
        if (bytes != 0) state_->queue.memcpy(destination, data_, bytes).wait_and_throw();
        return Status::ok;
    } catch (...) {
        return Status::backend_unavailable;
    }
}

Status SyclBuffer::validate_finite() noexcept {
    if (!state_ || !data_ || bytes_ == 0 || bytes_ % sizeof(double) != 0)
        return Status::invalid_argument;
    try {
        std::uint32_t invalid = 0;
        const auto* data = data_;
        const auto count = bytes_ / sizeof(double);
        {
            // The flag is the only host-visible transfer. The vector stays
            // device-resident, including on a numerical validation failure.
            sycl::buffer<std::uint32_t, 1> flag(&invalid, sycl::range<1>(1));
            state_->queue.submit([&](sycl::handler& handler) {
                auto result = flag.get_access<sycl::access::mode::read_write>(handler);
                handler.parallel_for(sycl::range<1>(count), [=](sycl::id<1> i) {
                    if (!sycl::isfinite(data[i[0]])) {
                        sycl::atomic_ref<std::uint32_t, sycl::memory_order::relaxed,
                            sycl::memory_scope::device,
                            sycl::access::address_space::global_space> atomic(result[0]);
                        atomic.store(1u);
                    }
                });
            }).wait_and_throw();
        }
        return invalid == 0 ? Status::ok : Status::numeric_overflow;
    } catch (...) { return Status::backend_unavailable; }
}

std::size_t SyclBuffer::size_bytes() const noexcept { return bytes_; }

SyclBackend::SyclBackend(std::shared_ptr<detail::SyclState> state)
    : state_(std::move(state)) {}
SyclBackend::~SyclBackend() = default;
SyclBackend::SyclBackend(SyclBackend&&) noexcept = default;
SyclBackend& SyclBackend::operator=(SyclBackend&&) noexcept = default;

std::unique_ptr<SyclBackend> SyclBackend::create(int device_ordinal,
                                                   Status& status) noexcept {
    if (device_ordinal < 0) {
        status = Status::backend_unavailable;
        return nullptr;
    }
    SyclPlacementRequest request;
    request.preferred_device_ordinal = device_ordinal;
    SyclPlacementResult result;
    return create_for_placement(request, result, status);
}

std::unique_ptr<SyclBackend> SyclBackend::create_for_placement(
    const SyclPlacementRequest& request, SyclPlacementResult& result,
    Status& status) noexcept {
    result = {};
    status = Status::backend_unavailable;
    if (request.preferred_device_ordinal < -1
        || request.preferred_numa_node < -1) {
        status = Status::invalid_argument;
        result.device_preference = PlacementOutcome::rejected;
        result.numa_placement = PlacementOutcome::rejected;
        return nullptr;
    }
    // The portable SYCL API exposes no standard mapping from a device to a
    // host NUMA node. Do not turn an advisory hint into a false guarantee.
    if (request.preferred_numa_node >= 0) {
        result.numa_placement = request.require_numa_node
            ? PlacementOutcome::rejected : PlacementOutcome::fallback;
        if (request.require_numa_node) {
            status = Status::backend_unavailable;
            return nullptr;
        }
    } else {
        result.numa_placement = PlacementOutcome::fallback;
    }
    try {
        const auto devices = sycl::device::get_devices(sycl::info::device_type::gpu);
        std::vector<sycl::device> supported;
        for (const auto& device : devices) {
            if (supports_math_fabric_fp64(device)) supported.push_back(device);
        }
        std::vector<std::size_t> eligible;
        for (std::size_t i = 0; i < supported.size(); ++i) {
            const auto memory = supported[i].get_info<sycl::info::device::global_mem_size>();
            if (memory >= request.minimum_total_device_memory_bytes)
                eligible.push_back(i);
        }
        if (eligible.empty()) return nullptr;

        std::size_t selected = eligible.front();
        if (request.preferred_device_ordinal >= 0) {
            const auto preferred = static_cast<std::size_t>(request.preferred_device_ordinal);
            const auto found = std::find(eligible.begin(), eligible.end(), preferred);
            if (found != eligible.end()) {
                selected = preferred;
                result.device_preference = PlacementOutcome::honored;
            } else {
                result.device_preference = PlacementOutcome::fallback;
            }
        } else {
            result.device_preference = PlacementOutcome::fallback;
        }
        auto state = std::make_shared<detail::SyclState>(
            supported[selected], static_cast<int>(selected));
        result.selected_device_ordinal = static_cast<int>(selected);
        result.selected_device_total_memory_bytes =
            supported[selected].get_info<sycl::info::device::global_mem_size>();
        auto backend = std::unique_ptr<SyclBackend>(
            new SyclBackend(std::move(state)));
        status = Status::ok;
        return backend;
    } catch (...) {
        return nullptr;
    }
}

int SyclBackend::device_count() noexcept {
    try {
        const auto devices = sycl::device::get_devices(sycl::info::device_type::gpu);
        std::size_t count = 0;
        for (const auto& device : devices)
            if (supports_math_fabric_fp64(device)) ++count;
        return count > static_cast<std::size_t>(std::numeric_limits<int>::max())
            ? std::numeric_limits<int>::max() : static_cast<int>(count);
    } catch (...) {
        return 0;
    }
}

BackendDescriptor SyclBackend::descriptor() const noexcept {
    return {BackendKind::sycl, operation_bit(Operation::vector_add),
            scalar_type_bit(ScalarType::f64),
            memory_domain_bit(MemoryDomain::accelerator_device),
            alignof(double), false, false, false, false};
}

std::unique_ptr<SyclBuffer> SyclBackend::allocate(std::size_t bytes) noexcept {
    if (!state_ || bytes == 0 || bytes % sizeof(double) != 0) return nullptr;
    try { return std::unique_ptr<SyclBuffer>(new SyclBuffer(state_, bytes)); }
    catch (...) { return nullptr; }
}

int SyclBackend::device_ordinal() const noexcept {
    return state_ ? state_->ordinal : -1;
}

Status SyclBackend::execute(const Invocation& invocation) noexcept {
    if (!state_ || invocation.operation != Operation::vector_add
        || invocation.scalar_type != ScalarType::f64
        || invocation.input_count != 2 || invocation.inputs == nullptr
        || invocation.output == nullptr || invocation.dimensions == nullptr
        || invocation.dimension_count != 1)
        return Status::invalid_argument;

    const std::size_t count = invocation.dimensions[0];
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(double))
        return Status::invalid_argument;
    const std::size_t required = count * sizeof(double);
    const auto valid = [this, required](const BufferView& view) {
        if (view.domain != MemoryDomain::accelerator_device
            || view.device_ordinal != state_->ordinal
            || view.native_handle == 0 || view.lifetime_owner == nullptr
            || view.bytes < required
            || view.alignment < alignof(double)
            || view.native_handle % alignof(double) != 0)
            return false;
        try {
            const auto* pointer = reinterpret_cast<const void*>(view.native_handle);
            return sycl::get_pointer_type(pointer, state_->context)
                == sycl::usm::alloc::device;
        } catch (...) { return false; }
    };

    if (!valid(invocation.inputs[0]) || !valid(invocation.inputs[1])
        || !valid(*invocation.output))
        return Status::invalid_argument;

    const auto* lhs = reinterpret_cast<const double*>(invocation.inputs[0].native_handle);
    const auto* rhs = reinterpret_cast<const double*>(invocation.inputs[1].native_handle);
    auto* output = reinterpret_cast<double*>(invocation.output->native_handle);
    const auto out_address = reinterpret_cast<std::uintptr_t>(output);
    const auto lhs_address = reinterpret_cast<std::uintptr_t>(lhs);
    const auto rhs_address = reinterpret_cast<std::uintptr_t>(rhs);
    if (required > std::numeric_limits<std::uintptr_t>::max() - out_address
        || required > std::numeric_limits<std::uintptr_t>::max() - lhs_address
        || required > std::numeric_limits<std::uintptr_t>::max() - rhs_address)
        return Status::invalid_argument;
    const auto overlaps = [required](std::uintptr_t a, std::uintptr_t b) {
        return a < b + required && b < a + required;
    };
    if ((output != lhs && overlaps(out_address, lhs_address))
        || (output != rhs && overlaps(out_address, rhs_address)))
        return Status::invalid_argument;
    if (count == 0) return Status::ok;
    try {
        state_->queue.submit([&](sycl::handler& handler) {
            handler.parallel_for(sycl::range<1>(count), [=](sycl::id<1> index) {
                const auto i = index[0];
                output[i] = lhs[i] + rhs[i];
            });
        }).wait_and_throw();
        return Status::ok;
    } catch (...) {
        return Status::backend_unavailable;
    }
}

} // namespace nvlink::math_fabric
