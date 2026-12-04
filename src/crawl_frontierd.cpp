// SPDX-License-Identifier: MIT
#include "crawl_frontier.h"

#include <atomic>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {
std::atomic<bool> stop_requested{false};
void signal_handler(int) { stop_requested.store(true, std::memory_order_relaxed); }

std::string value(int& index, int argc, char** argv, const std::string& flag) {
    if (++index >= argc) throw std::runtime_error(flag + " requires a value");
    return argv[index];
}

std::size_t number(const std::string& text, const std::string& name) {
    std::size_t consumed = 0;
    const auto result = std::stoull(text, &consumed);
    if (consumed != text.size()) throw std::runtime_error(name + " must be an unsigned integer");
    return static_cast<std::size_t>(result);
}

nvlink::broker::crawl::CrawlWorkerCertificateBinding binding(const std::string& text) {
    const auto first = text.find(',');
    const auto second = first == std::string::npos ? first : text.find(',', first + 1);
    if (first == std::string::npos || second == std::string::npos ||
        text.find(',', second + 1) != std::string::npos)
        throw std::runtime_error("--worker-binding must be SHA256HEX,TENANT,WORKER_ID");
    return {text.substr(0, first), text.substr(first + 1, second - first - 1),
            text.substr(second + 1)};
}

void usage() {
    std::cerr <<
        "Usage: crawl_frontierd --server-cert FILE --server-key FILE --client-ca FILE\n"
        "  --allow-domain DOMAIN             Allowed DNS domain (repeatable)\n"
        "  --worker-binding SHA256,TENANT,ID mTLS client certificate binding (repeatable)\n"
        "  --bind ADDRESS                    Default 127.0.0.1\n"
        "  --port PORT                       Default 19444; use 0 for an ephemeral port\n"
        "  --workers N                       Fixed connection workers, default 16 (1..64)\n"
        "  --max-queued N                    Queued connections, default 64 (1..128)\n"
        "  --max-pending N                   Default 4096 (1..10000)\n"
        "  --max-inflight N                  Default 32 (1..128)\n"
        "  --max-unique N                    Default 10000 (1..10000)\n"
        "  --max-depth N                     Default 16 (0..16)\n"
        "  --max-attempts N                  Default 3 (1..8)\n"
        "  --lease-ttl-secs N                Default 30 (30..3600)\n"
        "  --delay-ms N                      Per-host lease spacing, default 500 (minimum 100)\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        nvlink::broker::crawl::CrawlFrontierConfig frontier_config;
        nvlink::broker::crawl::CrawlFrontierHttpServerConfig server_config;
        bool have_cert = false, have_key = false, have_ca = false;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--help" || arg == "-h") { usage(); return 0; }
            else if (arg == "--allow-domain") frontier_config.allowed_domains.push_back(value(i, argc, argv, arg));
            else if (arg == "--worker-binding") server_config.workers.push_back(binding(value(i, argc, argv, arg)));
            else if (arg == "--server-cert") { server_config.server_certificate_chain_file = value(i, argc, argv, arg); have_cert = true; }
            else if (arg == "--server-key") { server_config.server_private_key_file = value(i, argc, argv, arg); have_key = true; }
            else if (arg == "--client-ca") { server_config.client_ca_file = value(i, argc, argv, arg); have_ca = true; }
            else if (arg == "--bind") server_config.bind_address = value(i, argc, argv, arg);
            else if (arg == "--port") {
                const auto parsed = number(value(i, argc, argv, arg), arg);
                if (parsed > 65535) throw std::runtime_error("--port must be in 0..=65535");
                server_config.port = static_cast<std::uint16_t>(parsed);
            }
            else if (arg == "--workers") server_config.connection_workers = number(value(i, argc, argv, arg), arg);
            else if (arg == "--max-queued") server_config.maximum_queued_connections = number(value(i, argc, argv, arg), arg);
            else if (arg == "--max-pending") frontier_config.max_pending = number(value(i, argc, argv, arg), arg);
            else if (arg == "--max-inflight") frontier_config.max_inflight = number(value(i, argc, argv, arg), arg);
            else if (arg == "--max-unique") frontier_config.max_unique_urls = number(value(i, argc, argv, arg), arg);
            else if (arg == "--max-depth") frontier_config.max_depth = number(value(i, argc, argv, arg), arg);
            else if (arg == "--max-attempts") {
                const auto parsed = number(value(i, argc, argv, arg), arg);
                if (parsed < 1 || parsed > 8) throw std::runtime_error("--max-attempts must be in 1..=8");
                frontier_config.max_attempts = static_cast<std::uint8_t>(parsed);
            }
            else if (arg == "--lease-ttl-secs") {
                const auto parsed = number(value(i, argc, argv, arg), arg);
                if (parsed < 30 || parsed > 3600) throw std::runtime_error("--lease-ttl-secs must be in 30..=3600");
                frontier_config.lease_ttl = std::chrono::seconds(parsed);
            }
            else if (arg == "--delay-ms") frontier_config.per_domain_delay = std::chrono::milliseconds(number(value(i, argc, argv, arg), arg));
            else throw std::runtime_error("unknown argument: " + arg);
        }
        if (!have_cert || !have_key || !have_ca) {
            usage();
            throw std::runtime_error("--server-cert, --server-key and --client-ca are required");
        }

        nvlink::broker::crawl::CrawlFrontierCoordinator coordinator(std::move(frontier_config));
        nvlink::broker::crawl::CrawlFrontierHttpServer server(coordinator, server_config);
        std::signal(SIGINT, signal_handler);
        std::signal(SIGTERM, signal_handler);
        std::thread stopper([&server] {
            while (!stop_requested.load(std::memory_order_relaxed))
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            server.stop();
        });
        std::cout << "Overhauled crawl frontier listening on "
                  << server_config.bind_address << ":" << server.local_port()
                  << " (TLS 1.3 mTLS required)\n";
        try {
            server.run();
        } catch (...) {
            stop_requested.store(true, std::memory_order_relaxed);
            server.stop();
            if (stopper.joinable()) stopper.join();
            throw;
        }
        stop_requested.store(true, std::memory_order_relaxed);
        if (stopper.joinable()) stopper.join();
        const auto snapshot = coordinator.snapshot();
        std::cout << "Frontier stopped: tracked=" << snapshot.tracked_urls
                  << " completed=" << snapshot.completed << " failed=" << snapshot.failed
                  << " pending=" << snapshot.pending << " inflight=" << snapshot.inflight << "\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "crawl_frontierd: " << error.what() << "\n";
        return 1;
    }
}
