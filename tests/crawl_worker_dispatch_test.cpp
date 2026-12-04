// SPDX-License-Identifier: MIT
#include "crawl_worker_dispatch.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <future>
#include <thread>

using namespace nvlink::crawler;
using namespace nvlink::broker;
using namespace std::chrono_literals;

int main() {
    CrawlFrontierConfig frontier_config;
    frontier_config.allowed_domains = {"example.com"};
    frontier_config.per_domain_delay = 100ms;
    CrawlFrontier frontier(frontier_config);
    assert(frontier.enqueue("https://example.com/page", 0) == CrawlFrontierResult::Accepted);

    WorkerPoolConfig worker_config;
    ClassWorkerPool workers(worker_config);
    WorkerAdmissionBudget admission(1, 1024);
    CrawlWorkerDispatchAdapter adapter(frontier, workers);

    // Saturation is observed before a URL lease is consumed. The queued item
    // remains available and its attempt number stays at zero.
    assert(admission.try_acquire(1));
    const bool rejected = adapter.claim_and_dispatch(
        "worker-a", 0ms, WorkerClass::Throughput, 128, admission,
        std::nullopt, std::nullopt,
        [](const CrawlLease&, const WorkerExecutionContext&) {
            return CrawlWorkOutcome::Completed;
        });
    assert(!rejected);
    assert(frontier.snapshot().pending == 1);
    assert(frontier.snapshot().inflight == 0);
    assert(admission.outstanding_requests() == 1);
    admission.release(1);

    std::promise<void> completed;
    auto done = completed.get_future();
    const bool accepted = adapter.claim_and_dispatch(
        "worker-a", 0ms, WorkerClass::Throughput, 128, admission,
        std::nullopt, std::nullopt,
        [&completed](const CrawlLease&, const WorkerExecutionContext&) {
            completed.set_value();
            return CrawlWorkOutcome::Completed;
        });
    assert(accepted);
    assert(done.wait_for(5s) == std::future_status::ready);

    for (int attempt = 0; attempt < 100 &&
         frontier.snapshot().completed != 1; ++attempt) {
        std::this_thread::sleep_for(5ms);
    }
    const auto snapshot = frontier.snapshot();
    assert(snapshot.completed == 1);
    assert(snapshot.pending == 0);
    assert(snapshot.inflight == 0);

    // Worker task completion releases the retained-payload reservation.
    for (int attempt = 0; attempt < 100 &&
         admission.outstanding_requests() != 0; ++attempt) {
        std::this_thread::sleep_for(5ms);
    }
    assert(admission.outstanding_requests() == 0);
    assert(admission.outstanding_payload_bytes() == 0);

    workers.stop();
    workers.join();
    return 0;
}
