// SPDX-License-Identifier: MIT
#pragma once

#include "crawl_fabric.h"
#include "worker_scheduler.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace nvlink::crawler {

enum class CrawlWorkOutcome {
    Completed,
    RetryableFailure,
    PermanentFailure,
};

/// Dispatches leased, already-prepared crawl work through Overhauled's
/// class-aware NUMA worker pools. The callback receives the lease as stable
/// work identity and should operate on caller-prepared bounded data; this
/// adapter never performs HTTP fetching.
class CrawlWorkerDispatchAdapter {
public:
    using Task = std::function<CrawlWorkOutcome(
        const CrawlLease&, const broker::WorkerExecutionContext&)>;

    CrawlWorkerDispatchAdapter(CrawlFrontier frontier,
                               broker::ClassWorkerPool& workers);
    CrawlWorkerDispatchAdapter(const CrawlWorkerDispatchAdapter&) = delete;
    CrawlWorkerDispatchAdapter& operator=(const CrawlWorkerDispatchAdapter&) = delete;

    /// Reserve process-wide queue capacity before enqueueing. The budget must
    /// outlive all submitted tasks (normally the broker server's budget).
    /// Claim one available lease from the shared frontier, then route it
    /// through the existing worker-class/NUMA scheduler. Returns false when
    /// no work is available or bounded admission rejects the task.
    bool claim_and_dispatch(
                  const std::string& worker_id,
                  std::chrono::milliseconds wait_timeout,
                  broker::WorkerClass worker_class,
                  std::size_t retained_payload_bytes,
                  broker::WorkerAdmissionBudget& admission,
                  std::optional<std::uint64_t> spatial_affinity_key,
                  std::optional<std::uint32_t> preferred_numa_node,
                  Task task);

    bool dispatch(const CrawlLease& lease,
                  broker::WorkerClass worker_class,
                  std::size_t retained_payload_bytes,
                  broker::WorkerAdmissionBudget& admission,
                  std::optional<std::uint64_t> spatial_affinity_key,
                  std::optional<std::uint32_t> preferred_numa_node,
                  Task task) noexcept;

private:
    class LeaseHeartbeat;

    bool dispatch_reserved(
        const CrawlLease& lease,
        broker::WorkerClass worker_class,
        std::optional<std::uint64_t> spatial_affinity_key,
        std::optional<std::uint32_t> preferred_numa_node,
        Task task,
        std::shared_ptr<void> reservation) noexcept;

    CrawlFrontier frontier_;
    broker::ClassWorkerPool& workers_;
    std::shared_ptr<LeaseHeartbeat> heartbeat_;
};

} // namespace nvlink::crawler
