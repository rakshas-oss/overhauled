// SPDX-License-Identifier: MIT
#include "crawl_fabric.h"

#include <cassert>
#include <stdexcept>
#include <chrono>
#include <thread>
#include <vector>

using namespace nvlink::crawler;
using namespace std::chrono_literals;

namespace {
CrawlFrontierConfig config() {
    CrawlFrontierConfig value;
    value.allowed_domains = {"example.com"};
    value.max_pending = 4;
    value.max_inflight = 2;
    value.max_unique_urls = 8;
    value.lease_ttl = 250ms;
    value.per_domain_delay = 100ms;
    value.max_total_bytes = 1024;
    return value;
}
}

int main() {
    {
        auto independent = config();
        independent.max_pending = 4096;
        independent.max_unique_urls = 2;
        CrawlFrontier frontier(independent);
        assert(frontier.enqueue("https://example.com/a", 0) == CrawlFrontierResult::Accepted);
        assert(frontier.enqueue("https://example.com/b", 0) == CrawlFrontierResult::Accepted);
        assert(frontier.snapshot().pending == 2);
        assert(frontier.lease_renew_interval() < independent.lease_ttl);
    }

    {
        CrawlFrontier frontier(config());
        std::size_t accepted = 0;
        std::size_t duplicates = 0;
        const auto batch_result = frontier.enqueue_batch(
            {"https://example.com/a", "https://example.com/b",
             "https://example.com/a"}, 0, &accepted, &duplicates);
        assert(batch_result == CrawlFrontierResult::Accepted);
        assert(accepted == 2);
        assert(duplicates == 1);
        assert(frontier.snapshot().pending == 2);

        auto small = config();
        small.max_pending = 1;
        small.max_unique_urls = 4;
        CrawlFrontier bounded(small);
        const auto rejected = bounded.enqueue_batch(
            {"https://example.com/a", "https://example.com/b"},
            0, &accepted, &duplicates);
        assert(rejected == CrawlFrontierResult::QueueFull);
        assert(bounded.snapshot().tracked_urls == 0);
    }

    {
        CrawlFrontier frontier(config());
        assert(frontier.enqueue("https://example.com/a", 0) == CrawlFrontierResult::Accepted);
        assert(frontier.enqueue("https://EXAMPLE.com/a#fragment", 0) == CrawlFrontierResult::InvalidUrl);
        assert(frontier.enqueue("https://example.com/a", 0) == CrawlFrontierResult::Duplicate);
        assert(frontier.enqueue("https://sub.example.com/b", 1) == CrawlFrontierResult::Accepted);
        assert(frontier.enqueue("https://example.net/c", 0) == CrawlFrontierResult::InvalidUrl);
        assert(frontier.enqueue("http://127.0.0.1/", 0) == CrawlFrontierResult::InvalidUrl);
        assert(frontier.enqueue("file:///etc/passwd", 0) == CrawlFrontierResult::InvalidUrl);
        assert(frontier.enqueue("https://user@example.com/", 0) == CrawlFrontierResult::InvalidUrl);
        assert(frontier.enqueue("https://example.com/deep", 17) == CrawlFrontierResult::DepthLimit);
        assert(frontier.snapshot().tracked_urls == 2);
    }

    {
        CrawlFrontier frontier(config());
        assert(frontier.enqueue("https://example.com/a", 0) == CrawlFrontierResult::Accepted);
        assert(frontier.enqueue("https://example.com/b", 0) == CrawlFrontierResult::Accepted);
        const auto first = frontier.claim("worker-a");
        assert(first.has_value());
        assert(first->attempt == 1);
        assert(frontier.complete(*first) == CrawlFrontierResult::Accepted);

        const auto started = std::chrono::steady_clock::now();
        const auto second = frontier.claim("worker-b", 500ms);
        const auto elapsed = std::chrono::steady_clock::now() - started;
        assert(second.has_value());
        assert(second->url != first->url);
        assert(elapsed >= 75ms);
        assert(frontier.complete(*second) == CrawlFrontierResult::Accepted);
        const auto snapshot = frontier.snapshot();
        assert(snapshot.completed == 2);
        assert(snapshot.inflight == 0);
    }

    {
        CrawlFrontier frontier(config());
        assert(frontier.enqueue("https://example.com/retry", 0) == CrawlFrontierResult::Accepted);
        const auto stale = frontier.claim("worker-a");
        assert(stale.has_value());
        std::this_thread::sleep_for(300ms);
        const auto current = frontier.claim("worker-b", 300ms);
        assert(current.has_value());
        assert(current->url == stale->url);
        assert(current->attempt == 2);
        assert(frontier.complete(*stale) == CrawlFrontierResult::InvalidLease);
        assert(frontier.complete(*current) == CrawlFrontierResult::Accepted);
    }

    {
        auto bounded = config();
        bounded.max_pending = 1;
        bounded.max_unique_urls = 2;
        CrawlFrontier frontier(bounded);
        assert(frontier.enqueue("https://example.com/a", 0) == CrawlFrontierResult::Accepted);
        assert(frontier.enqueue("https://example.com/b", 0) == CrawlFrontierResult::QueueFull);
        const auto lease = frontier.claim("worker-a");
        assert(lease.has_value());
        assert(frontier.fail(*lease, true) == CrawlFrontierResult::Accepted);
        const auto retry = frontier.claim("worker-b", 500ms);
        assert(retry.has_value());
        assert(retry->attempt == 2);
        assert(frontier.fail(*retry, false) == CrawlFrontierResult::Accepted);
        assert(frontier.snapshot().failed == 1);
        assert(frontier.enqueue("https://example.com/b", 0) == CrawlFrontierResult::Accepted);
    }

    {
        CrawlFrontier frontier(config());
        assert(frontier.reserve_download_bytes(800));
        assert(!frontier.reserve_download_bytes(300));
        assert(frontier.snapshot().downloaded_bytes == 800);
    }

    {
        auto invalid = config();
        invalid.max_inflight = 129;
        bool rejected = false;
        try { CrawlFrontier frontier(invalid); }
        catch (const std::invalid_argument&) { rejected = true; }
        assert(rejected);
    }

    return 0;
}
