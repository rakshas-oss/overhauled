// SPDX-License-Identifier: MIT
#include "sycl_backend.h"

#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <vector>

using nvlink::math_fabric::Invocation;
using nvlink::math_fabric::Operation;
using nvlink::math_fabric::ScalarType;
using nvlink::math_fabric::Status;
using nvlink::math_fabric::SyclBackend;

int main() {
    if (SyclBackend::device_count() == 0) return 77;

    Status status = Status::backend_unavailable;
    auto backend = SyclBackend::create(0, status);
    if (!backend || status != Status::ok) return 77;

    constexpr std::size_t count = 257;
    const std::size_t bytes = count * sizeof(double);
    auto lhs = backend->allocate(bytes);
    auto rhs = backend->allocate(bytes);
    auto output = backend->allocate(bytes);
    if (!lhs || !rhs || !output) return 77;

    std::array<double, count> a{}, b{}, expected{}, actual{};
    for (std::size_t i = 0; i < count; ++i) {
        a[i] = static_cast<double>(i) * 0.25;
        b[i] = static_cast<double>(i) * -0.5;
        expected[i] = a[i] + b[i];
    }
    assert(lhs->write(a.data(), bytes) == Status::ok);
    assert(rhs->write(b.data(), bytes) == Status::ok);

    const auto input_a = lhs->view();
    const auto input_b = rhs->view();
    auto result = output->view();
    const std::size_t dimensions[] = {count};
    Invocation invocation;
    invocation.operation = Operation::vector_add;
    invocation.scalar_type = ScalarType::f64;
    const nvlink::math_fabric::BufferView inputs[] = {input_a, input_b};
    invocation.inputs = inputs;
    invocation.input_count = 2;
    invocation.output = &result;
    invocation.dimensions = dimensions;
    invocation.dimension_count = 1;

    assert(backend->execute(invocation) == Status::ok);
    assert(output->read(actual.data(), bytes) == Status::ok);
    for (std::size_t i = 0; i < count; ++i)
        assert(std::fabs(actual[i] - expected[i]) < 1e-12);

    // A buffer from another device ordinal must not be accepted.
    result.device_ordinal = backend->device_ordinal() + 1;
    assert(backend->execute(invocation) == Status::invalid_argument);
    return 0;
}
