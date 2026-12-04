// SPDX-License-Identifier: MIT
#include "crawl_fabric_http_server.h"

#include <cassert>
#include <string>

using namespace nvlink::crawler;

int main() {
    CrawlFrontierConfig frontier_config;
    frontier_config.allowed_domains = {"example.com"};
    CrawlFrontier frontier(frontier_config);

    CrawlFrontierHttpServerConfig config;
    config.server_certificate_chain_file = "not-opened.pem";
    config.server_private_key_file = "not-opened.key";
    config.client_ca_file = "not-opened-ca.pem";

    auto rejected = [&](const CrawlFrontierHttpServerConfig& candidate) {
        try {
            CrawlFrontierHttpServer server(frontier, candidate);
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };

    // The server is not constructible without an explicit mTLS client map.
    assert(rejected(config));

    // Fingerprints and principal identifiers are checked before TLS files load.
    config.clients.push_back({std::string(64, '0'), "tenant-a", "worker-a"});
    assert(rejected(config));

    config.clients.push_back({std::string(64, '0'), "tenant-a", "worker-b"});
    assert(rejected(config));

    config.clients.clear();
    config.clients.push_back({std::string(64, '0'), "tenant-a", "worker-a"});
    config.clients.push_back({std::string(64, '1'), "tenant-a", "worker-a"});
    assert(rejected(config));

    config.clients.clear();
    config.clients.push_back({std::string(64, '0'), "../tenant", "worker-a"});
    assert(rejected(config));

    config.clients.clear();
    config.clients.push_back({std::string(64, '0'), "tenant-a", "../worker"});
    assert(rejected(config));

    return 0;
}
