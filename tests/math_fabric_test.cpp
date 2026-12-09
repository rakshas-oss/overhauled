// SPDX-License-Identifier: MIT
#include "math_fabric.h"

#include <array>
#include <cassert>
#include <cmath>
#include <limits>

using nvlink::math_fabric::Status;

namespace {
class FakeBackend final : public nvlink::math_fabric::Backend {
public:
    explicit FakeBackend(nvlink::math_fabric::BackendDescriptor descriptor)
        : descriptor_(descriptor) {}
    nvlink::math_fabric::BackendDescriptor descriptor() const noexcept override {
        return descriptor_;
    }
    Status execute(const nvlink::math_fabric::Invocation&) noexcept override {
        ++executions;
        return Status::ok;
    }
    int executions{0};
private:
    nvlink::math_fabric::BackendDescriptor descriptor_;
};
} // namespace

int main() {
    std::array<double, 4> a{{1.0, 2.0, 3.0, 4.0}};
    std::array<double, 4> b{{5.0, 6.0, 7.0, 8.0}};
    std::array<double, 4> out{{0.0, 0.0, 0.0, 0.0}};

    assert(nvlink::math_fabric::add({a.data(), a.size()}, {b.data(), b.size()},
                                   {out.data(), out.size()}) == Status::ok);
    assert((out == std::array<double, 4>{{6.0, 8.0, 10.0, 12.0}}));
    assert(nvlink::math_fabric::subtract({b.data(), b.size()}, {a.data(), a.size()},
                                        {out.data(), out.size()}) == Status::ok);
    assert((out == std::array<double, 4>{{4.0, 4.0, 4.0, 4.0}}));
    assert(nvlink::math_fabric::hadamard({a.data(), a.size()}, {b.data(), b.size()},
                                         {out.data(), out.size()}) == Status::ok);
    assert((out == std::array<double, 4>{{5.0, 12.0, 21.0, 32.0}}));

    assert(nvlink::math_fabric::scale({a.data(), a.size()}, 2.0,
                                      {a.data(), a.size()}) == Status::ok);
    assert((a == std::array<double, 4>{{2.0, 4.0, 6.0, 8.0}}));

    double scalar = -1.0;
    assert(nvlink::math_fabric::dot({a.data(), a.size()}, {b.data(), b.size()}, scalar)
           == Status::ok);
    assert(std::fabs(scalar - 140.0) < 1e-12);
    assert(nvlink::math_fabric::norm_l2({a.data(), a.size()}, scalar) == Status::ok);
    assert(std::fabs(scalar - std::sqrt(120.0)) < 1e-12);

    std::array<double, 6> lhs{{1.0, 2.0, 99.0, 3.0, 4.0, 99.0}};
    std::array<double, 6> rhs{{5.0, 6.0, 7.0, 8.0, 9.0, 10.0}};
    std::array<double, 4> product{{-1.0, -1.0, -1.0, -1.0}};
    assert(nvlink::math_fabric::matmul({lhs.data(), 2, 2, 3},
                                       {rhs.data(), 2, 2, 2},
                                       {product.data(), 2, 2, 2}) == Status::ok);
    assert((product == std::array<double, 4>{{19.0, 22.0, 43.0, 50.0}}));

    // Prepared plans can be divided into disjoint tiles and submitted to the
    // existing worker pool without another broker or scheduler hop.
    std::array<double, 4> tiled{{-1.0, -1.0, -1.0, -1.0}};
    nvlink::math_fabric::MatmulPlan plan;
    assert(nvlink::math_fabric::prepare_matmul(
        {lhs.data(), 2, 2, 3}, {rhs.data(), 2, 2, 2},
        {tiled.data(), 2, 2, 2}, plan) == Status::ok);
    assert(nvlink::math_fabric::matmul_tile(
        plan, {0, 1, 0, 2}) == Status::ok);
    assert(nvlink::math_fabric::matmul_tile(
        plan, {1, 2, 0, 2}) == Status::ok);
    assert((tiled == std::array<double, 4>{{19.0, 22.0, 43.0, 50.0}}));
    assert(nvlink::math_fabric::matmul_tile(
        plan, {0, 3, 0, 2}) == Status::invalid_argument);

    const auto before = product;
    assert(nvlink::math_fabric::matmul({lhs.data(), 2, 2, 3},
                                       {rhs.data(), 2, 2, 2},
                                       {lhs.data(), 2, 2, 3}) == Status::invalid_argument);
    assert(product == before);

    std::array<double, 2> huge{{std::numeric_limits<double>::max(),
                                std::numeric_limits<double>::max()}};
    std::array<double, 2> ones{{std::numeric_limits<double>::max(), 1.0}};
    std::array<double, 2> untouched{{17.0, 19.0}};
    assert(nvlink::math_fabric::add({huge.data(), 2}, {ones.data(), 2},
                                    {untouched.data(), 2}) == Status::numeric_overflow);
    assert((untouched == std::array<double, 2>{{17.0, 19.0}}));

    // Null non-empty vector views are rejected before pointer dereference.
    double null_sentinel = 41.0;
    assert(nvlink::math_fabric::add({nullptr, 1}, {b.data(), 1},
                                    {&null_sentinel, 1}) == Status::invalid_argument);
    assert(null_sentinel == 41.0);
    assert(nvlink::math_fabric::add({a.data(), 1}, {b.data(), 1},
                                    {nullptr, 1}) == Status::invalid_argument);
    assert(nvlink::math_fabric::norm_l2({nullptr, 1}, scalar)
           == Status::invalid_argument);

    // Non-finite input and scalar arguments fail before output writes.
    std::array<double, 2> non_finite{{1.0, std::numeric_limits<double>::quiet_NaN()}};
    assert(nvlink::math_fabric::add({non_finite.data(), 2}, {ones.data(), 2},
                                    {untouched.data(), 2}) == Status::invalid_argument);
    assert((untouched == std::array<double, 2>{{17.0, 19.0}}));
    assert(nvlink::math_fabric::scale({a.data(), 2},
                                      std::numeric_limits<double>::infinity(),
                                      {untouched.data(), 2}) == Status::invalid_argument);
    assert((untouched == std::array<double, 2>{{17.0, 19.0}}));

    // Partial input/output overlap is rejected without corrupting the source.
    std::array<double, 4> overlapping{{1.0, 2.0, 3.0, 4.0}};
    const auto overlap_before = overlapping;
    assert(nvlink::math_fabric::add({overlapping.data(), 3}, {b.data(), 3},
                                    {overlapping.data() + 1, 3}) == Status::invalid_argument);
    assert(overlapping == overlap_before);

    // Conversion of an extended-precision dot result to double is checked.
    std::array<double, 1> max_value{{std::numeric_limits<double>::max()}};
    std::array<double, 1> two{{2.0}};
    double overflow_result = 123.0;
    assert(nvlink::math_fabric::dot({max_value.data(), 1}, {two.data(), 1},
                                   overflow_result) == Status::numeric_overflow);
    assert(overflow_result == 123.0);

    // Matrix overflow must leave the caller's output sentinel untouched.
    std::array<double, 1> matrix_lhs{{std::numeric_limits<double>::max()}};
    std::array<double, 1> matrix_rhs{{2.0}};
    std::array<double, 1> matrix_output{{77.0}};
    assert(nvlink::math_fabric::matmul({matrix_lhs.data(), 1, 1, 1},
                                       {matrix_rhs.data(), 1, 1, 1},
                                       {matrix_output.data(), 1, 1, 1})
           == Status::numeric_overflow);
    assert(matrix_output[0] == 77.0);

    // Reject impossible dimension/stride spans before dereferencing input memory.
    const auto largest = std::numeric_limits<std::size_t>::max();
    nvlink::math_fabric::MatmulPlan invalid_plan;
    assert(nvlink::math_fabric::prepare_matmul(
        {matrix_lhs.data(), largest, 1, 2},
        {matrix_rhs.data(), 1, 1, 1},
        {matrix_output.data(), largest, 1, 1},
        invalid_plan) == Status::invalid_argument);

    assert(nvlink::math_fabric::add({a.data(), 2}, {b.data(), 3},
                                    {out.data(), 4}) == Status::size_mismatch);
    assert(nvlink::math_fabric::dot({a.data(), 2}, {b.data(), 3}, scalar)
           == Status::size_mismatch);
    assert(nvlink::math_fabric::matmul({lhs.data(), 2, 2, 3},
                                       {rhs.data(), 2, 2, 2},
                                       {product.data(), 1, 4, 4})
           == Status::shape_mismatch);

    // The Math Fabric umbrella retains the established pairwise stream API.
    nvlink::math_fabric::MultivariateAccumulator stats(2);
    std::array<double, nvlink::math_fabric::kMaxDimensions> row{};
    row[0] = 1.0; row[1] = 2.0;
    assert(stats.observe(row, 0b11));
    row[0] = 2.0; row[1] = 4.0;
    assert(stats.observe(row, 0b11));
    const auto summary = stats.snapshot();
    assert(summary.pair_counts[1] == 2);
    assert(std::fabs(summary.correlation[1] - 1.0) < 1e-12);


    // Backend selection respects device memory and advertised capabilities.
    using namespace nvlink::math_fabric;
    FakeBackend cpu({BackendKind::cpu, operation_bit(Operation::matmul),
                     scalar_type_bit(ScalarType::f64),
                     memory_domain_bit(MemoryDomain::host), 1, true, false, false, false});
    FakeBackend cuda({BackendKind::cuda, operation_bit(Operation::matmul),
                      scalar_type_bit(ScalarType::f64),
                      memory_domain_bit(MemoryDomain::host) | memory_domain_bit(MemoryDomain::cuda_device),
                      64, true, true, true, true});
    Backend* backends[] = {&cpu, &cuda};
    Backend* selected = nullptr;
    BackendRequest request;
    request.operation = Operation::matmul;
    request.scalar_type = ScalarType::f64;
    request.required_memory_domains = memory_domain_bit(MemoryDomain::host)
        | memory_domain_bit(MemoryDomain::cuda_device);
    request.provided_alignment = 64;
    request.needs_strides = true;
    request.needs_async = true;
    request.needs_peer_memory = true;
    request.needs_mixed_memory_domains = true;
    request.prefer_kind = true;
    request.preferred_kind = BackendKind::cuda;
    assert(select_backend(backends, 2, request, selected) == Status::ok);
    assert(selected == &cuda);

    // A null backend array with a non-zero count is rejected and clears output.
    selected = &cpu;
    assert(select_backend(nullptr, 1, request, selected) == Status::invalid_argument);
    assert(selected == nullptr);

    request.require_preferred_kind = true;
    assert(select_backend(backends, 2, request, selected) == Status::ok);
    // Neither registered backend advertises accelerator_device. Even with
    // fallback enabled, this request must remain unavailable.
    request.required_memory_domains = memory_domain_bit(MemoryDomain::host)
        | memory_domain_bit(MemoryDomain::accelerator_device);
    assert(select_backend(backends, 2, request, selected) == Status::backend_unavailable);
    assert(selected == nullptr); // strict device policy never silently falls back
    request.require_preferred_kind = false;
    assert(select_backend(backends, 2, request, selected) == Status::backend_unavailable);

    request.require_preferred_kind = true;
    request.prefer_kind = false;
    assert(select_backend(backends, 2, request, selected) == Status::invalid_argument);
    request.require_preferred_kind = false;
    request.prefer_kind = false;
    // Relax the device requirement and optional execution features; with no
    // backend preference the ordinary CPU reference path is now eligible.
    request.required_memory_domains = memory_domain_bit(MemoryDomain::host);
    request.prefer_kind = false;
    request.needs_async = false;
    request.needs_peer_memory = false;
    request.needs_mixed_memory_domains = false;
    assert(select_backend(backends, 2, request, selected) == Status::ok);
    assert(selected == &cpu);

    // SYCL has a distinct backend identity but uses the generic accelerator
    // memory domain. Selection remains capability-only and fails closed.
    FakeBackend sycl({BackendKind::sycl, operation_bit(Operation::vector_add),
                      scalar_type_bit(ScalarType::f64),
                      memory_domain_bit(MemoryDomain::accelerator_device),
                      1, false, true, false, false});
    Backend* sycl_backends[] = {&cpu, &sycl};
    BackendRequest sycl_request;
    sycl_request.operation = Operation::vector_add;
    sycl_request.scalar_type = ScalarType::f64;
    sycl_request.required_memory_domains =
        memory_domain_bit(MemoryDomain::accelerator_device);
    sycl_request.provided_alignment = alignof(double);
    sycl_request.prefer_kind = true;
    sycl_request.preferred_kind = BackendKind::sycl;
    sycl_request.require_preferred_kind = true;
    assert(select_backend(sycl_backends, 2, sycl_request, selected) == Status::ok);
    assert(selected == &sycl);
    assert(selected->descriptor().kind == BackendKind::sycl);
    sycl_request.required_memory_domains = memory_domain_bit(MemoryDomain::cuda_device);
    assert(select_backend(sycl_backends, 2, sycl_request, selected) == Status::backend_unavailable);
    assert(selected == nullptr); // CUDA memory is never reinterpreted as SYCL memory

    return 0;
}
