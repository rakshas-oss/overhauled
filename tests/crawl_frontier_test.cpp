// SPDX-License-Identifier: MIT
#include "crawl_frontier.h"

#include <cassert>
#include <chrono>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace nvlink::broker::crawl;

static CrawlFrontierConfig config() {
    CrawlFrontierConfig value;
    value.allowed_domains = {"example.org"};
    value.per_domain_delay = std::chrono::milliseconds(100);
    value.lease_ttl = std::chrono::milliseconds(250);
    value.max_pending = 8;
    value.max_inflight = 4;
    value.max_unique_urls = 8;
    return value;
}

int main() {
    {
        CrawlFrontierCoordinator frontier(config());
        const auto inserted = frontier.enqueue_batch(
            {"https://EXAMPLE.org/a#fragment", "https://example.org/a"}, 0);
        assert(inserted.accepted == 1);
        assert(inserted.duplicates == 1);
        const auto first = frontier.claim("worker-a", std::chrono::milliseconds(0));
        assert(first.lease.has_value());
        assert(first.lease->attempt == 1);
        const auto idle = frontier.claim("worker-b", std::chrono::milliseconds(0));
        assert(!idle.lease.has_value());
        assert(!idle.done); // An active lease may still discover child URLs.
        assert(!frontier.complete(CrawlFrontierLease{
            first.lease->url, first.lease->depth, "worker-b",
            first.lease->attempt, first.lease->lease_token}));
        assert(frontier.complete(*first.lease));
        const auto done = frontier.claim("worker-b", std::chrono::milliseconds(0));
        assert(!done.lease.has_value() && done.done);
        const auto snapshot = frontier.snapshot();
        assert(snapshot.completed == 1 && snapshot.tracked_urls == 1);
    }

    {
        CrawlFrontierCoordinator frontier(config());
        frontier.enqueue_batch({"https://example.org/a"}, 0);
        const auto stale = frontier.claim("worker-a", std::chrono::milliseconds(0));
        assert(stale.lease.has_value());
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const auto reassigned = frontier.claim("worker-b", std::chrono::milliseconds(500));
        assert(reassigned.lease.has_value());
        assert(reassigned.lease->url == stale.lease->url);
        assert(reassigned.lease->attempt == 2);
        assert(!frontier.complete(*stale.lease)); // Fencing rejects expired lease tokens.
        assert(frontier.complete(*reassigned.lease));
    }

    {
        auto bounded = config();
        bounded.max_pending = 1;
        bounded.max_unique_urls = 2;
        CrawlFrontierCoordinator frontier(bounded);
        bool rejected = false;
        try {
            frontier.enqueue_batch({"https://example.org/a", "https://example.org/b"}, 0);
        } catch (const std::runtime_error& error) {
            rejected = std::string(error.what()) == "queue_full";
        }
        assert(rejected);
        assert(frontier.snapshot().tracked_urls == 0); // Batch admission is atomic.
        bool outside = false;
        try {
            frontier.enqueue_batch({"https://other.example.net/a"}, 0);
        } catch (const std::runtime_error& error) {
            outside = std::string(error.what()) == "invalid_url";
        }
        assert(outside);
    }

    {
        CrawlFrontierCoordinator frontier(config());
        frontier.enqueue_batch({"https://example.org/a", "https://other.example.org/b"}, 0);
        const auto a = frontier.claim("worker-a", std::chrono::milliseconds(0));
        const auto b = frontier.claim("worker-b", std::chrono::milliseconds(0));
        assert(a.lease && b.lease);
        assert(a.lease->url != b.lease->url);
        assert(!frontier.claim("worker-c", std::chrono::milliseconds(0)).done);
        assert(frontier.complete(*a.lease));
        assert(frontier.complete(*b.lease));
        assert(frontier.claim("worker-c", std::chrono::milliseconds(0)).done);
    }

    {
        auto depth_bounded = config();
        depth_bounded.max_depth = 1;
        CrawlFrontierCoordinator frontier(depth_bounded);
        bool rejected = false;
        try {
            frontier.enqueue_batch({"https://example.org/deeper"}, 2);
        } catch (const std::runtime_error& error) {
            rejected = std::string(error.what()) == "depth_limit";
        }
        assert(rejected);
    }

    {
        auto small_global_cap = config();
        small_global_cap.max_unique_urls = 2;
        // A looser pending ceiling is harmless: the unique ceiling is tighter.
        CrawlFrontierCoordinator frontier(small_global_cap);
        const auto inserted = frontier.enqueue_batch(
            {"https://example.org/a", "https://example.org/b"}, 0);
        assert(inserted.accepted == 2);
        assert(frontier.snapshot().pending == 2);
    }

    {
        CrawlFrontierHttpServerConfig bad;
        bool rejected = false;
        try {
            auto remote_config = config();
            remote_config.lease_ttl = std::chrono::seconds(30);
            CrawlFrontierCoordinator frontier(remote_config);
            CrawlFrontierHttpServer server(frontier, bad);
        } catch (const std::exception&) {
            rejected = true;
        }
        assert(rejected); // No mTLS listener is allowed without certificate bindings.
    }

    {
        CrawlFrontierConfig short_lease_config = config();
        CrawlFrontierCoordinator short_lease_frontier(short_lease_config);
        CrawlFrontierHttpServerConfig remote_config;
        remote_config.server_certificate_chain_file = "not-opened.pem";
        remote_config.server_private_key_file = "not-opened.key";
        remote_config.client_ca_file = "not-opened-ca.pem";
        remote_config.workers = {
            {std::string(64, 'a'), "tenant-a", "worker-a"},
        };
        bool remote_ttl_rejected = false;
        try {
            CrawlFrontierHttpServer server(short_lease_frontier, remote_config);
        } catch (const std::exception& error) {
            remote_ttl_rejected =
                std::string(error.what()).find("at least 30 seconds") != std::string::npos;
        }
        assert(remote_ttl_rejected);
    }

    {
        CrawlFrontierConfig frontier_config = config();
        frontier_config.lease_ttl = std::chrono::seconds(30);
        CrawlFrontierCoordinator frontier(frontier_config);
        CrawlFrontierHttpServerConfig server_config;
        server_config.server_certificate_chain_file = "not-opened.pem";
        server_config.server_private_key_file = "not-opened.key";
        server_config.client_ca_file = "not-opened-ca.pem";
        server_config.workers = {
            {std::string(64, 'a'), "tenant-a", "worker-a"},
            {std::string(64, 'b'), "tenant-b", "worker-b"},
        };
        bool tenant_isolation_enforced = false;
        try {
            CrawlFrontierHttpServer server(frontier, server_config);
        } catch (const std::exception& error) {
            tenant_isolation_enforced =
                std::string(error.what()).find("one tenant") != std::string::npos;
        }
        assert(tenant_isolation_enforced);
    }
    return 0;
}
