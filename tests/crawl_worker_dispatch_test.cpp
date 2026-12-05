// SPDX-License-Identifier: MIT
#include "crawl_worker_dispatch.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <thread>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::cerr << "CHECK failed: " #condition << " at " << __FILE__      \
                      << ':' << __LINE__ << '\n';                              \
            std::abort();                                                       \
        }                                                                       \
    } while (false)

using namespace nvlink::crawler;
using namespace nvlink::broker;
using namespace std::chrono_literals;

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::cerr << "CHECK failed: " #condition << " at " << __FILE__ << ':' << __LINE__ << std::endl; \
        std::abort(); \
    } \
} while (false)

int main() {
    CrawlFrontierConfig frontier_config;
    frontier_config.allowed_domains = {"example.com"};
    frontier_config.lease_ttl = 250ms;
    frontier_config.per_domain_delay = 100ms;
    CrawlFrontier frontier(frontier_config);
    CHECK(frontier.enqueue("https://example.com/page", 0) == CrawlFrontierResult::Accepted);

    WorkerPoolConfig worker_config;
    ClassWorkerPool workers(worker_config);
    WorkerAdmissionBudget admission(1, 1024);
    CrawlWorkerDispatchAdapter adapter(frontier, workers);

    // Saturation is observed before a URL lease is consumed. The queued item
    // remains available and its attempt number stays at zero.
    CHECK(admission.try_acquire(1));
    const bool rejected = adapter.claim_and_dispatch(
        "worker-a", 0ms, WorkerClass::Throughput, 128, admission,
        std::nullopt, std::nullopt,
        [](const CrawlLease&, const WorkerExecutionContext&) {
            return CrawlWorkOutcome::Completed;
        });
    CHECK(!rejected);
    CHECK(frontier.snapshot().pending == 1);
    CHECK(frontier.snapshot().inflight == 0);
    CHECK(admission.outstanding_requests() == 1);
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
    CHECK(accepted);
    CHECK(done.wait_for(5s) == std::future_status::ready);

    for (int attempt = 0; attempt < 100 &&
         frontier.snapshot().completed != 1; ++attempt) {
        std::this_thread::sleep_for(5ms);
    }
    const auto snapshot = frontier.snapshot();
    CHECK(snapshot.completed == 1);
    CHECK(snapshot.pending == 0);
    CHECK(snapshot.inflight == 0);

    // Worker task completion releases the retained-payload reservation.
    for (int attempt = 0; attempt < 100 &&
         admission.outstanding_requests() != 0; ++attempt) {
        std::this_thread::sleep_for(5ms);
    }
    CHECK(admission.outstanding_requests() == 0);
    CHECK(admission.outstanding_payload_bytes() == 0);

    // Hold all dedicated Throughput workers so a second crawl task remains
    // queued beyond its 250 ms lease TTL. The adapter heartbeat must renew it.
    std::atomic<int> blockers_started{0};
    std::atomic<bool> release_blockers{false};
    for (int index = 0; index < 4; ++index) {
        const bool blocker_queued = workers.enqueue(
            WorkerClass::Throughput, std::nullopt, std::nullopt,
            [&blockers_started, &release_blockers](const WorkerExecutionContext&) {
                blockers_started.fetch_add(1, std::memory_order_acq_rel);
                while (!release_blockers.load(std::memory_order_acquire))
                    std::this_thread::sleep_for(1ms);
            });
        CHECK(blocker_queued);
    }
    const auto blockers_deadline = std::chrono::steady_clock::now() + 5s;
    while (blockers_started.load(std::memory_order_acquire) != 4 &&
           std::chrono::steady_clock::now() < blockers_deadline) {
        std::this_thread::sleep_for(1ms);
    }
    CHECK(blockers_started.load(std::memory_order_acquire) == 4);

    CHECK(frontier.enqueue("https://sub.example.com/queued", 0) ==
           CrawlFrontierResult::Accepted);
    std::promise<void> queued_completed;
    auto queued_done = queued_completed.get_future();
    // Allow the bounded per-host pacing gate to elapse before dispatch.
    // Claim explicitly here so this section isolates queue retention and lease
    // heartbeat behavior; claim_and_dispatch is exercised above.
    auto queued_lease = frontier.claim("worker-a", 200ms);
    CHECK(queued_lease.has_value());
    const bool queued_accepted = adapter.dispatch(
        *queued_lease, WorkerClass::Throughput, 128, admission,
        std::nullopt, std::nullopt,
        [&queued_completed](const CrawlLease&, const WorkerExecutionContext&) {
            queued_completed.set_value();
            return CrawlWorkOutcome::Completed;
        });
    CHECK(queued_accepted);

    std::this_thread::sleep_for(400ms);
    // A second worker must not be able to claim the still-heartbeating URL.
    CHECK(!frontier.claim("worker-b", 0ms).has_value());

    release_blockers.store(true, std::memory_order_release);
    CHECK(queued_done.wait_for(5s) == std::future_status::ready);
    for (int attempt = 0; attempt < 100 &&
         frontier.snapshot().completed != 2; ++attempt) {
        std::this_thread::sleep_for(5ms);
    }
    CHECK(frontier.snapshot().completed == 2);

    workers.stop();
    workers.join();
    return 0;
}
