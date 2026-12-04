// SPDX-License-Identifier: MIT
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace nvlink::broker::crawl {

struct CrawlFrontierConfig {
    std::vector<std::string> allowed_domains;
    std::size_t max_pending = 4096;
    std::size_t max_inflight = 32;
    std::size_t max_unique_urls = 10000;
    std::size_t max_depth = 16;
    std::size_t max_links_per_page = 128;
    std::uint8_t max_attempts = 3;
    std::chrono::milliseconds lease_ttl{30000};
    std::chrono::milliseconds per_domain_delay{500};
};

struct CrawlFrontierLease {
    std::string url;
    std::size_t depth = 0;
    std::string worker_id;
    std::uint8_t attempt = 0;
    std::string lease_token;
};

struct CrawlFrontierClaim {
    std::optional<CrawlFrontierLease> lease;
    bool done = false;
};

struct CrawlFrontierEnqueueResult {
    std::size_t accepted = 0;
    std::size_t duplicates = 0;
};

struct CrawlFrontierSnapshot {
    std::size_t pending = 0;
    std::size_t inflight = 0;
    std::size_t completed = 0;
    std::size_t failed = 0;
    std::size_t tracked_urls = 0;
};

class CrawlFrontierCoordinator {
public:
    explicit CrawlFrontierCoordinator(CrawlFrontierConfig config);
    ~CrawlFrontierCoordinator();
    CrawlFrontierCoordinator(const CrawlFrontierCoordinator&) = delete;
    CrawlFrontierCoordinator& operator=(const CrawlFrontierCoordinator&) = delete;

    CrawlFrontierEnqueueResult enqueue_batch(
        const std::vector<std::string>& urls, std::size_t depth);
    CrawlFrontierClaim claim(const std::string& worker_id,
                             std::chrono::milliseconds wait);
    bool complete(const CrawlFrontierLease& lease);
    bool fail(const CrawlFrontierLease& lease, bool retryable);
    bool renew(const CrawlFrontierLease& lease);
    CrawlFrontierSnapshot snapshot() const;
    std::chrono::milliseconds lease_ttl() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

struct CrawlWorkerCertificateBinding {
    // SHA-256 fingerprint of the mTLS client leaf certificate, lowercase hex.
    std::string certificate_sha256;
    std::string tenant;
    std::string worker_id;
};

struct CrawlFrontierHttpServerConfig {
    std::string bind_address = "127.0.0.1";
    std::uint16_t port = 19444;
    std::string server_certificate_chain_file;
    std::string server_private_key_file;
    std::string client_ca_file;
    std::vector<CrawlWorkerCertificateBinding> workers;
    std::size_t connection_workers = 16;
    std::size_t maximum_queued_connections = 64;
    std::uint32_t socket_timeout_seconds = 15;
    std::size_t maximum_requests_per_connection = 4096;
};

class CrawlFrontierHttpServer {
public:
    CrawlFrontierHttpServer(CrawlFrontierCoordinator& coordinator,
                            const CrawlFrontierHttpServerConfig& config);
    CrawlFrontierHttpServer(const CrawlFrontierHttpServer&) = delete;
    CrawlFrontierHttpServer& operator=(const CrawlFrontierHttpServer&) = delete;
    ~CrawlFrontierHttpServer();
    void run();
    void stop() noexcept;
    std::uint16_t local_port() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace nvlink::broker::crawl
