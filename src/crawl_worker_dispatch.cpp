// SPDX-License-Identifier: MIT
#include "crawl_worker_dispatch.h"

#include <algorithm>
#include <condition_variable>
#include <memory>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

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

// One adapter-owned heartbeat thread renews all queued and executing leases.
// This keeps lease maintenance independent from the NUMA worker queues and
// avoids creating one OS thread per crawl task.
class CrawlWorkerDispatchAdapter::LeaseHeartbeat {
public:
    explicit LeaseHeartbeat(CrawlFrontier frontier)
        : frontier_(std::move(frontier)),
          interval_(frontier_.lease_renew_interval()),
          thread_([this] { run(); }) {}

    ~LeaseHeartbeat() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        changed_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    bool track(const CrawlLease& lease) noexcept {
        try {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                leases_[lease.lease_token] = lease;
            }
            changed_.notify_one();
            return true;
        } catch (...) {
            return false;
        }
    }

    void untrack(const std::string& token) noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        leases_.erase(token);
    }

private:
    void run() noexcept {
        for (;;) {
            std::vector<CrawlLease> snapshot;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                changed_.wait_for(lock, interval_);
                if (stopping_) return;
                try {
                    snapshot.reserve(leases_.size());
                    for (const auto& item : leases_) snapshot.push_back(item.second);
                } catch (...) {
                    // A transient allocation failure must not terminate the
                    // broker process; leases still expire and are fenced.
                    continue;
                }
            }

            for (const auto& lease : snapshot) {
                if (frontier_.renew(lease) == CrawlFrontierResult::Accepted) continue;
                std::lock_guard<std::mutex> lock(mutex_);
                leases_.erase(lease.lease_token);
            }
        }
    }

    CrawlFrontier frontier_;
    const std::chrono::milliseconds interval_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::unordered_map<std::string, CrawlLease> leases_;
    bool stopping_{false};
    std::thread thread_;
};

CrawlWorkerDispatchAdapter::CrawlWorkerDispatchAdapter(
    CrawlFrontier frontier, broker::ClassWorkerPool& workers)
    : frontier_(std::move(frontier)),
      workers_(workers),
      heartbeat_(std::make_shared<LeaseHeartbeat>(frontier_)) {}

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

        // Keep admission reservations short while avoiding lease attempts
        // when the worker queue cannot accept work.
        const auto bounded_wait = std::max(
            std::chrono::milliseconds::zero(),
            std::min(wait_timeout, std::chrono::milliseconds(100)));
        claimed = frontier_.claim(worker_id, bounded_wait);
        if (!claimed) return false;

        return dispatch_reserved(*claimed, worker_class, spatial_affinity_key,
                                 preferred_numa_node, std::move(task),
                                 std::move(reservation));
    } catch (...) {
        if (claimed) (void)frontier_.fail(*claimed, true);
        if (!reservation) admission.release(retained_payload_bytes);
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
    auto heartbeat = heartbeat_;
    if (!heartbeat || !heartbeat->track(lease)) {
        (void)frontier_.fail(lease, true);
        return false;
    }

    bool queued = false;
    try {
        queued = workers_.enqueue(
            worker_class, spatial_affinity_key, preferred_numa_node,
            [frontier, heartbeat, lease, task = std::move(task), reservation](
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
                heartbeat->untrack(lease.lease_token);
                // Reservation remains alive through task completion and the
                // terminal lease transition, then returns the global budget.
                (void)reservation;
            });
    } catch (...) {
        queued = false;
    }

    if (!queued) {
        heartbeat->untrack(lease.lease_token);
        (void)frontier_.fail(lease, true);
        return false;
    }
    return true;
}

} // namespace nvlink::crawler
