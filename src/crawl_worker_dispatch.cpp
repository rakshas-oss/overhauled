// SPDX-License-Identifier: MIT
#include "crawl_worker_dispatch.h"

#include <memory>
#include <utility>

namespace nvlink::crawler {
namespace {
struct AdmissionRelease {
    broker::WorkerAdmissionBudget* budget{nullptr};
    std::size_t bytes{0};
    ~AdmissionRelease() {
        if (budget != nullptr) budget->release(bytes);
    }
};
} // namespace

CrawlWorkerDispatchAdapter::CrawlWorkerDispatchAdapter(
    CrawlFrontier frontier, broker::ClassWorkerPool& workers) noexcept
    : frontier_(std::move(frontier)), workers_(workers) {}

bool CrawlWorkerDispatchAdapter::claim_and_dispatch(
    const std::string& worker_id,
    std::chrono::milliseconds wait_timeout,
    broker::WorkerClass worker_class,
    std::size_t retained_payload_bytes,
    broker::WorkerAdmissionBudget& admission,
    std::optional<std::uint64_t> spatial_affinity_key,
    std::optional<std::uint32_t> preferred_numa_node,
    Task task) {
    try {
        const auto lease = frontier_.claim(worker_id, wait_timeout);
        if (!lease) return false;
        return dispatch(*lease, worker_class, retained_payload_bytes, admission,
                        spatial_affinity_key, preferred_numa_node, std::move(task));
    } catch (...) {
        return false;
    }
}

bool CrawlWorkerDispatchAdapter::dispatch(
    const CrawlLease& lease,
    broker::WorkerClass worker_class,
    std::size_t retained_payload_bytes,
    broker::WorkerAdmissionBudget& admission,
    std::optional<std::uint64_t> spatial_affinity_key,
    std::optional<std::uint32_t> preferred_numa_node,
    Task task) noexcept {
    if (!task || !admission.try_acquire(retained_payload_bytes)) {
        (void)frontier_.fail(lease, true);
        return false;
    }

    auto reservation = std::make_shared<AdmissionRelease>();
    reservation->budget = &admission;
    reservation->bytes = retained_payload_bytes;
    const auto frontier = frontier_;
    bool queued = false;
    try {
        queued = workers_.enqueue(
            worker_class, spatial_affinity_key, preferred_numa_node,
            [frontier, lease, task = std::move(task), reservation](
                const broker::WorkerExecutionContext& context) mutable {
                CrawlWorkOutcome outcome = CrawlWorkOutcome::RetryableFailure;
                try {
                    outcome = task(lease, context);
                } catch (...) {
                    outcome = CrawlWorkOutcome::RetryableFailure;
                }
                switch (outcome) {
                    case CrawlWorkOutcome::Completed:
                        (void)frontier.complete(lease);
                        break;
                    case CrawlWorkOutcome::RetryableFailure:
                        (void)frontier.fail(lease, true);
                        break;
                    case CrawlWorkOutcome::PermanentFailure:
                        (void)frontier.fail(lease, false);
                        break;
                }
                // reservation is released after the work callback and lease
                // transition have both completed.
                (void)reservation;
            });
    } catch (...) {
        queued = false;
    }

    if (!queued) {
        reservation.reset();
        (void)frontier_.fail(lease, true);
        return false;
    }
    return true;
}

} // namespace nvlink::crawler
