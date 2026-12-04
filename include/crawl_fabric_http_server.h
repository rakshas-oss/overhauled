// SPDX-License-Identifier: MIT
#pragma once

#include "crawl_fabric.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nvlink::crawler {

struct CrawlClientBinding {
    std::string certificate_sha256;
    std::string tenant;
    std::string worker_id;
};

struct CrawlFrontierHttpServerConfig {
    std::string bind_address{"127.0.0.1"};
    std::uint16_t port{19444};
    std::string server_certificate_chain_file;
    std::string server_private_key_file;
    std::string client_ca_file;
    std::vector<CrawlClientBinding> clients;
    std::size_t connection_workers{4};
    std::size_t maximum_queued_connections{64};
    std::uint32_t socket_timeout_seconds{15};
    std::size_t maximum_requests_per_connection{256};
};

/// Optional TLS 1.3 mutual-authentication adapter for a CrawlFrontier.
/// It is deliberately separate from BRK1/BRK2 and the WASM artifact handoff
/// listener. One server instance represents one tenant/frontier.
class CrawlFrontierHttpServer {
public:
    CrawlFrontierHttpServer(CrawlFrontier& frontier,
                            const CrawlFrontierHttpServerConfig& config);
    CrawlFrontierHttpServer(const CrawlFrontierHttpServer&) = delete;
    CrawlFrontierHttpServer& operator=(const CrawlFrontierHttpServer&) = delete;
    ~CrawlFrontierHttpServer();

    void run(); // blocking accept loop
    void stop() noexcept;
    std::uint16_t local_port() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace nvlink::crawler
