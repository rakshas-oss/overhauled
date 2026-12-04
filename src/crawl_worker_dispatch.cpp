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
    if (!task || !admission.try_acquire(retained_payload_bytes)) return false;

    std::shared_ptr<AdmissionRelease> reservation;
    std::optional<CrawlLease> claimed;
    try {
        reservation = std::make_shared<AdmissionRelease>();
        reservation->budget = &admission;
        reservation->bytes = retained_payload_bytes;

        // Reserve broker admission before leasing. Under pressure this leaves
        // the URL pending rather than consuming a retry attempt and requeueing.
        claimed = frontier_.claim(worker_id, wait_timeout);
        if (!claimed) return false;

        const auto frontier = frontier_;
        const bool queued = workers_.enqueue(
            worker_class, spatial_affinity_key, preferred_numa_node,
            [frontier, lease = *claimed, task = std::move(task), reservation](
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
                (void)reservation;
            });
        if (!queued) (void)frontier_.fail(*claimed, true);
        return queued;
    } catch (...) {
        if (claimed) (void)frontier_.fail(*claimed, true);
        reservation.reset();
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

    std::shared_ptr<AdmissionRelease> reservation;
    try {
        reservation = std::make_shared<AdmissionRelease>();
    } catch (...) {
        admission.release(retained_payload_bytes);
        (void)frontier_.fail(lease, true);
        return false;
    }
    reservation->budget = &admission;
    reservation->bytes = retained_payload_bytes;
    const bool accepted = dispatch_reserved(
        lease, worker_class, spatial_affinity_key, preferred_numa_node,
        std::move(task), std::move(reservation));
    return accepted;
}

bool CrawlWorkerDispatchAdapter::dispatch_reserved(
    const CrawlLease& lease,
    broker::WorkerClass worker_class,
    std::optional<std::uint64_t> spatial_affinity_key,
    std::optional<std::uint32_t> preferred_numa_node,
    Task task,
    std::shared_ptr<void> reservation) noexcept {
    if (!task || !reservation) {
        (void)frontier_.fail(lease, true);
        return false;
    }

    auto frontier = frontier_;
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
                // Reservation remains alive through task completion and the
                // terminal lease transition, then returns the global budget.
                (void)reservation;
            });
    } catch (...) {
        queued = false;
    }

    if (!queued) {
        (void)frontier_.fail(lease, true);
        return false;
    }
    return true;
}

} // namespace nvlink::crawler
