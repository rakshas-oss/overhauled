// SPDX-License-Identifier: MIT
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace nvlink::crawler {

struct CrawlFrontierConfig {
    std::vector<std::string> allowed_domains;
    std::size_t max_pending{4096};
    std::size_t max_inflight{32};
    std::size_t max_unique_urls{10000};
    std::size_t max_depth{2};
    std::size_t max_links_per_page{128};
    std::uint8_t max_attempts{3};
    std::chrono::milliseconds lease_ttl{30000};
    std::chrono::milliseconds per_domain_delay{500};
    std::size_t max_total_bytes{64U * 1024U * 1024U};
};

struct CrawlLease {
    std::string url;
    std::size_t depth{0};
    std::string worker_id;
    std::uint8_t attempt{0};
    std::string lease_token;
};

struct CrawlFrontierSnapshot {
    std::size_t pending{0};
    std::size_t inflight{0};
    std::size_t completed{0};
    std::size_t failed{0};
    std::size_t tracked_urls{0};
    std::size_t downloaded_bytes{0};
};

enum class CrawlFrontierResult {
    Accepted,
    Duplicate,
    QueueFull,
    UniqueUrlLimit,
    DepthLimit,
    InvalidUrl,
    InvalidWorker,
    InvalidLease,
    ByteBudgetExceeded,
};

/// Bounded in-process frontier implementing the crawl-fabric/1 lease contract.
///
/// YuKKi-OS remains the URL canonicalization, DNS/robots and HTTP-fetch
/// authority. This class validates the allowlisted hostname and coordinates
/// short-lived work leases; it never opens sockets or fetches URLs.
class CrawlFrontier {
public:
    explicit CrawlFrontier(const CrawlFrontierConfig& config);
    CrawlFrontier(const CrawlFrontier&) noexcept = default;
    CrawlFrontier& operator=(const CrawlFrontier&) noexcept = default;

    CrawlFrontierResult enqueue(const std::string& canonical_url,
                                std::size_t depth) noexcept;
    CrawlFrontierResult enqueue_batch(const std::vector<std::string>& canonical_urls,
                                      std::size_t depth,
                                      std::size_t* accepted,
                                      std::size_t* duplicates) noexcept;
    std::optional<CrawlLease> claim(
        const std::string& worker_id,
        std::chrono::milliseconds wait_timeout = std::chrono::milliseconds{0});
    CrawlFrontierResult complete(const CrawlLease& lease) noexcept;
    CrawlFrontierResult fail(const CrawlLease& lease, bool retryable) noexcept;
    CrawlFrontierResult renew(const CrawlLease& lease) noexcept;

    bool reserve_download_bytes(std::size_t bytes) noexcept;
    CrawlFrontierSnapshot snapshot() const noexcept;
    std::size_t max_total_bytes() const noexcept;
    std::size_t max_depth() const noexcept;
    std::size_t max_links_per_page() const noexcept;
    std::chrono::milliseconds lease_renew_interval() const noexcept;
    bool allows_domains(const std::vector<std::string>& domains) const noexcept;

private:
    class Impl;
    std::shared_ptr<Impl> impl_;
};

} // namespace nvlink::crawler
