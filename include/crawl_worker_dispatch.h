// SPDX-License-Identifier: MIT
#pragma once

#include "crawl_fabric.h"
#include "worker_scheduler.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>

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
                               broker::ClassWorkerPool& workers) noexcept;

    /// Reserve process-wide queue capacity before enqueueing. The budget must
    /// outlive all submitted tasks (normally the broker server's budget).
    bool dispatch(const CrawlLease& lease,
                  broker::WorkerClass worker_class,
                  std::size_t retained_payload_bytes,
                  broker::WorkerAdmissionBudget& admission,
                  std::optional<std::uint64_t> spatial_affinity_key,
                  std::optional<std::uint32_t> preferred_numa_node,
                  Task task) noexcept;

private:
    CrawlFrontier frontier_;
    broker::ClassWorkerPool& workers_;
};

} // namespace nvlink::crawler
