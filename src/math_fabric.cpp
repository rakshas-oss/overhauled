// SPDX-License-Identifier: MIT
#include "math_fabric.h"
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
#include "overhauled_core.h"
#endif

#include <cmath>
#include <cstdint>
#include <limits>

namespace nvlink::math_fabric {
namespace {

struct ByteRange {
    std::uintptr_t begin{0};
    std::uintptr_t end{0};
    bool valid{false};
};

ByteRange byte_range(const double* data, std::size_t count) noexcept {
    if (count == 0) return {0, 0, true};
    if (data == nullptr || count > std::numeric_limits<std::size_t>::max() / sizeof(double))
        return {};
    const auto begin = reinterpret_cast<std::uintptr_t>(data);
    const auto bytes = count * sizeof(double);
    if (begin > std::numeric_limits<std::uintptr_t>::max() - bytes) return {};
    return {begin, begin + bytes, true};
}

bool overlaps(const ByteRange& a, const ByteRange& b) noexcept {
    return a.begin < b.end && b.begin < a.end;
}

Status validate_vector(ConstVectorView view) noexcept {
    if (view.size != 0 && view.data == nullptr) return Status::invalid_argument;
    if (!byte_range(view.data, view.size).valid) return Status::invalid_argument;
    for (std::size_t i = 0; i < view.size; ++i) {
        if (!std::isfinite(view.data[i])) return Status::invalid_argument;
    }
    return Status::ok;
}

Status validate_vector_output(VectorView view) noexcept {
    if (view.size != 0 && view.data == nullptr) return Status::invalid_argument;
    return byte_range(view.data, view.size).valid
        ? Status::ok : Status::invalid_argument;
}

Status validate_elementwise(ConstVectorView lhs, ConstVectorView rhs,
                            VectorView output) noexcept {
    if (lhs.size != rhs.size || lhs.size != output.size) return Status::size_mismatch;
    const auto a = validate_vector(lhs);
    if (a != Status::ok) return a;
    const auto b = validate_vector(rhs);
    if (b != Status::ok) return b;
    const auto o = validate_vector_output(output);
    if (o != Status::ok) return o;
    const auto out_range = byte_range(output.data, output.size);
    const auto lhs_range = byte_range(lhs.data, lhs.size);
    const auto rhs_range = byte_range(rhs.data, rhs.size);
    if ((overlaps(out_range, lhs_range) && output.data != lhs.data)
        || (overlaps(out_range, rhs_range) && output.data != rhs.data))
        return Status::invalid_argument;
    return Status::ok;
}

Status validate_matrix(ConstMatrixView view) noexcept {
    if (view.rows == 0 || view.columns == 0) return Status::ok;
    if (view.data == nullptr || view.stride < view.columns) return Status::invalid_argument;
    if (view.rows - 1 > (std::numeric_limits<std::size_t>::max() - view.columns)
                            / view.stride)
        return Status::invalid_argument;
    const auto span = (view.rows - 1) * view.stride + view.columns;
    if (!byte_range(view.data, span).valid) return Status::invalid_argument;
    for (std::size_t r = 0; r < view.rows; ++r) {
        for (std::size_t c = 0; c < view.columns; ++c) {
            if (!std::isfinite(view.data[r * view.stride + c]))
                return Status::invalid_argument;
        }
    }
    return Status::ok;
}

Status validate_matrix_output(MatrixView view) noexcept {
    if (view.rows == 0 || view.columns == 0) return Status::ok;
    if (view.data == nullptr || view.stride < view.columns) return Status::invalid_argument;
    if (view.rows - 1 > (std::numeric_limits<std::size_t>::max() - view.columns)
                            / view.stride)
        return Status::invalid_argument;
    const auto span = (view.rows - 1) * view.stride + view.columns;
    return byte_range(view.data, span).valid
        ? Status::ok : Status::invalid_argument;
}

long double product_sum(ConstMatrixView lhs, ConstMatrixView rhs,
                        std::size_t row, std::size_t column) noexcept {
    long double sum = 0.0L;
    for (std::size_t k = 0; k < lhs.columns; ++k) {
        sum += static_cast<long double>(lhs.data[row * lhs.stride + k])
             * static_cast<long double>(rhs.data[k * rhs.stride + column]);
    }
    return sum;
}

} // namespace

Status add(ConstVectorView lhs, ConstVectorView rhs, VectorView output) noexcept {
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    return static_cast<Status>(overhauled_core_binary_v1(0, lhs.data, lhs.size,
        rhs.data, rhs.size, output.data, output.size));
#endif
    const auto status = validate_elementwise(lhs, rhs, output);
    if (status != Status::ok) return status;
    for (std::size_t i = 0; i < lhs.size; ++i) {
        if (!std::isfinite(lhs.data[i] + rhs.data[i])) return Status::numeric_overflow;
    }
    for (std::size_t i = 0; i < lhs.size; ++i) output.data[i] = lhs.data[i] + rhs.data[i];
    return Status::ok;
}

Status subtract(ConstVectorView lhs, ConstVectorView rhs, VectorView output) noexcept {
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    return static_cast<Status>(overhauled_core_binary_v1(1, lhs.data, lhs.size,
        rhs.data, rhs.size, output.data, output.size));
#endif
    const auto status = validate_elementwise(lhs, rhs, output);
    if (status != Status::ok) return status;
    for (std::size_t i = 0; i < lhs.size; ++i) {
        if (!std::isfinite(lhs.data[i] - rhs.data[i])) return Status::numeric_overflow;
    }
    for (std::size_t i = 0; i < lhs.size; ++i) output.data[i] = lhs.data[i] - rhs.data[i];
    return Status::ok;
}

Status hadamard(ConstVectorView lhs, ConstVectorView rhs, VectorView output) noexcept {
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    return static_cast<Status>(overhauled_core_binary_v1(2, lhs.data, lhs.size,
        rhs.data, rhs.size, output.data, output.size));
#endif
    const auto status = validate_elementwise(lhs, rhs, output);
    if (status != Status::ok) return status;
    for (std::size_t i = 0; i < lhs.size; ++i) {
        if (!std::isfinite(lhs.data[i] * rhs.data[i])) return Status::numeric_overflow;
    }
    for (std::size_t i = 0; i < lhs.size; ++i) output.data[i] = lhs.data[i] * rhs.data[i];
    return Status::ok;
}

Status scale(ConstVectorView input, double factor, VectorView output) noexcept {
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    return static_cast<Status>(overhauled_core_scale_v1(input.data, input.size,
        factor, output.data, output.size));
#endif
    if (input.size != output.size) return Status::size_mismatch;
    const auto input_status = validate_vector(input);
    if (input_status != Status::ok) return input_status;
    const auto output_status = validate_vector_output(output);
    if (output_status != Status::ok) return output_status;
    const auto in_range = byte_range(input.data, input.size);
    const auto out_range = byte_range(output.data, output.size);
    if (overlaps(in_range, out_range) && input.data != output.data)
        return Status::invalid_argument;
    if (!std::isfinite(factor)) return Status::invalid_argument;
    for (std::size_t i = 0; i < input.size; ++i) {
        if (!std::isfinite(input.data[i] * factor)) return Status::numeric_overflow;
    }
    for (std::size_t i = 0; i < input.size; ++i) output.data[i] = input.data[i] * factor;
    return Status::ok;
}

Status dot(ConstVectorView lhs, ConstVectorView rhs, double& result) noexcept {
    if (lhs.size != rhs.size) return Status::size_mismatch;
    const auto a = validate_vector(lhs);
    if (a != Status::ok) return a;
    const auto b = validate_vector(rhs);
    if (b != Status::ok) return b;
    long double sum = 0.0L;
    for (std::size_t i = 0; i < lhs.size; ++i)
        sum += static_cast<long double>(lhs.data[i]) * static_cast<long double>(rhs.data[i]);
    const double value = static_cast<double>(sum);
    if (!std::isfinite(value)) return Status::numeric_overflow;
    result = value;
    return Status::ok;
}

Status norm_l2(ConstVectorView input, double& result) noexcept {
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    return static_cast<Status>(overhauled_core_norm_v1(input.data, input.size, &result));
#endif
    const auto status = validate_vector(input);
    if (status != Status::ok) return status;
    double value = 0.0;
    for (std::size_t i = 0; i < input.size; ++i)
        value = std::hypot(value, input.data[i]);
    if (!std::isfinite(value)) return Status::numeric_overflow;
    result = value;
    return Status::ok;
}

Status prepare_matmul(ConstMatrixView lhs, ConstMatrixView rhs,
                      MatrixView output, MatmulPlan& plan) noexcept {
    plan = MatmulPlan{};
    if (lhs.columns != rhs.rows || output.rows != lhs.rows
        || output.columns != rhs.columns) {
        plan.status = Status::shape_mismatch;
        return plan.status;
    }
    const auto a = validate_matrix(lhs);
    if (a != Status::ok) { plan.status = a; return a; }
    const auto b = validate_matrix(rhs);
    if (b != Status::ok) { plan.status = b; return b; }
    const auto o = validate_matrix_output(output);
    if (o != Status::ok) { plan.status = o; return o; }

    const auto lhs_span = lhs.rows == 0 || lhs.columns == 0
        ? 0 : (lhs.rows - 1) * lhs.stride + lhs.columns;
    const auto rhs_span = rhs.rows == 0 || rhs.columns == 0
        ? 0 : (rhs.rows - 1) * rhs.stride + rhs.columns;
    const auto out_span = output.rows == 0 || output.columns == 0
        ? 0 : (output.rows - 1) * output.stride + output.columns;
    const auto out_range = byte_range(output.data, out_span);
    if (overlaps(out_range, byte_range(lhs.data, lhs_span))
        || overlaps(out_range, byte_range(rhs.data, rhs_span))) {
        plan.status = Status::invalid_argument;
        return plan.status;
    }
    plan.lhs = lhs;
    plan.rhs = rhs;
    plan.output = output;
    plan.status = Status::ok;
    return plan.status;
}

Status matmul_tile(const MatmulPlan& plan, MatrixTile tile) noexcept {
    if (plan.status != Status::ok) return plan.status;
    if (tile.row_begin >= tile.row_end || tile.row_end > plan.output.rows
        || tile.column_begin >= tile.column_end
        || tile.column_end > plan.output.columns)
        return Status::invalid_argument;

    // Validate the entire tile before writing any element, so overflow cannot
    // leave a partially updated tile. Different workers may safely own
    // non-overlapping tiles of the same prepared plan.
    for (std::size_t r = tile.row_begin; r < tile.row_end; ++r) {
        for (std::size_t c = tile.column_begin; c < tile.column_end; ++c) {
            if (!std::isfinite(static_cast<double>(
                    product_sum(plan.lhs, plan.rhs, r, c))))
                return Status::numeric_overflow;
        }
    }
    for (std::size_t r = tile.row_begin; r < tile.row_end; ++r) {
        for (std::size_t c = tile.column_begin; c < tile.column_end; ++c)
            plan.output.data[r * plan.output.stride + c] =
                static_cast<double>(product_sum(plan.lhs, plan.rhs, r, c));
    }
    return Status::ok;
}

Status matmul(ConstMatrixView lhs, ConstMatrixView rhs, MatrixView output) noexcept {
    MatmulPlan plan;
    const auto status = prepare_matmul(lhs, rhs, output, plan);
    if (status != Status::ok) return status;
    if (output.rows == 0 || output.columns == 0) return Status::ok;
    return matmul_tile(plan, MatrixTile{0, output.rows, 0, output.columns});
}


Status select_backend(Backend* const* backends, std::size_t backend_count,
                      const BackendRequest& request, Backend*& selected) noexcept {
    selected = nullptr;
    if (backend_count != 0 && backends == nullptr) return Status::invalid_argument;
    if (request.require_preferred_kind && !request.prefer_kind)
        return Status::invalid_argument;

    const auto matches = [&request](Backend* backend) noexcept {
        if (backend == nullptr) return false;
        const auto caps = backend->descriptor();
        if ((caps.operations & operation_bit(request.operation)) == 0
            || (caps.scalar_types & scalar_type_bit(request.scalar_type)) == 0
            || (caps.memory_domains & request.required_memory_domains) != request.required_memory_domains)
            return false;
        if (caps.minimum_alignment > request.provided_alignment) return false;
        if (request.needs_strides && !caps.strided_tensors) return false;
        if (request.needs_async && !caps.asynchronous_execution) return false;
        if (request.needs_peer_memory && !caps.peer_memory) return false;
        if (request.needs_mixed_memory_domains && !caps.mixed_memory_domains) return false;
        return true;
    };

    if (request.prefer_kind) {
        for (std::size_t i = 0; i < backend_count; ++i) {
            if (backends[i] != nullptr
                && backends[i]->descriptor().kind == request.preferred_kind
                && matches(backends[i])) {
                selected = backends[i];
                return Status::ok;
            }
        }
        if (request.require_preferred_kind) return Status::backend_unavailable;
    }

    for (std::size_t i = 0; i < backend_count; ++i) {
        if (matches(backends[i])) {
            selected = backends[i];
            return Status::ok;
        }
    }
    return Status::backend_unavailable;
}

} // namespace nvlink::math_fabric
