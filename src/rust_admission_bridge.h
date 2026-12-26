// SPDX-License-Identifier: MIT
#pragma once
#include "overhauled_core.h"
#include <stdexcept>

namespace nvlink::broker::rust_core {

// The existing broker completion shared_ptr retains this object through queued
// and active work. No per-request allocation or additional scheduler hop.
class AdmissionBudget {
public:
    AdmissionBudget(std::size_t requests, std::size_t bytes)
        : handle_(overhauled_core_budget_new_v1(requests, bytes)) {
        if (!handle_) throw std::invalid_argument("worker admission budgets must be greater than zero");
    }
    ~AdmissionBudget() { overhauled_core_budget_drop_v1(handle_); }
    AdmissionBudget(const AdmissionBudget&) = delete;
    AdmissionBudget& operator=(const AdmissionBudget&) = delete;
    bool try_acquire(std::size_t bytes) noexcept {
        return overhauled_core_budget_acquire_v1(handle_, bytes);
    }
    void release(std::size_t bytes) noexcept {
        overhauled_core_budget_release_v1(handle_, bytes);
    }
private:
    OhCoreBudget* handle_;
};

} // namespace nvlink::broker::rust_core
