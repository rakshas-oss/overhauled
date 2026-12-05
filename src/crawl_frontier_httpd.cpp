// SPDX-License-Identifier: MIT
// Linux bootstrap for the independent crawl-frontier mTLS service.
// The configuration contains certificate paths and must be a regular file
// owned by the service account with mode 0600.
#include "crawl_fabric_http_server.h"

#include <boost/json.hpp>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace json = boost::json;
using namespace nvlink::crawler;

namespace {
volatile std::sig_atomic_t stop_requested = 0;
void on_signal(int) { stop_requested = 1; }

void validate_private_key_file(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) throw std::runtime_error("cannot open TLS private key without following symlinks");
    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_uid != ::geteuid() || (st.st_mode & 0077) != 0 ||
        st.st_size <= 0 || st.st_size > 1024 * 1024) {
        ::close(fd);
        throw std::runtime_error("TLS private key must be a regular file owned by this account, mode 0600, <=1 MiB");
    }
    ::close(fd);
}

std::string read_protected_config(const char* path) {
    const int fd = ::open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) throw std::runtime_error("cannot open configuration without following symlinks");
    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_uid != ::geteuid() || (st.st_mode & 0077) != 0 ||
        st.st_size <= 0 || st.st_size > 1024 * 1024) {
        ::close(fd);
        throw std::runtime_error("configuration must be a regular file owned by this account, mode 0600, <=1 MiB");
    }
    std::string content(static_cast<std::size_t>(st.st_size), '\0');
    std::size_t offset = 0;
    while (offset < content.size()) {
        const auto count = ::read(fd, &content[offset], content.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            ::close(fd);
            throw std::runtime_error("could not read complete configuration");
        }
        offset += static_cast<std::size_t>(count);
    }
    ::close(fd);
    return content;
}

const json::object& obj(const json::value& value, const char* name) {
    if (!value.is_object()) throw std::runtime_error(std::string(name) + " must be an object");
    return value.as_object();
}
const json::array& arr(const json::value& value, const char* name) {
    if (!value.is_array()) throw std::runtime_error(std::string(name) + " must be an array");
    return value.as_array();
}
std::string str(const json::object& object, const char* key) {
    const auto it = object.find(key);
    if (it == object.end() || !it->value().is_string() || it->value().as_string().empty())
        throw std::runtime_error(std::string("missing or invalid string: ") + key);
    return std::string(it->value().as_string().data(), it->value().as_string().size());
}
std::uint64_t number(const json::object& object, const char* key, std::uint64_t fallback) {
    const auto it = object.find(key);
    if (it == object.end()) return fallback;
    if (it->value().is_uint64()) return it->value().as_uint64();
    if (it->value().is_int64() && it->value().as_int64() >= 0)
        return static_cast<std::uint64_t>(it->value().as_int64());
    throw std::runtime_error(std::string("invalid non-negative integer: ") + key);
}
std::size_t bounded_size(const json::object& object, const char* key,
                         std::uint64_t fallback, std::uint64_t maximum) {
    const auto value = number(object, key, fallback);
    if (value > maximum || value > static_cast<std::uint64_t>(SIZE_MAX))
        throw std::runtime_error(std::string(key) + " exceeds its supported range");
    return static_cast<std::size_t>(value);
}
}

int main(int argc, char** argv) {
    try {
        if (argc != 2) {
            std::cerr << "usage: crawl_frontier_httpd <protected-config.json>\n";
            return 2;
        }
        const auto document = json::parse(read_protected_config(argv[1]));
        const auto& root = obj(document, "configuration");
        const auto& frontier_json = obj(root.at("frontier"), "frontier");
        CrawlFrontierConfig frontier_config;
        for (const auto& item : arr(frontier_json.at("allowed_domains"), "allowed_domains")) {
            if (!item.is_string() || item.as_string().empty() || item.as_string().size() > 253)
                throw std::runtime_error("allowed_domains contains an invalid domain");
            frontier_config.allowed_domains.emplace_back(item.as_string().data(), item.as_string().size());
        }
        frontier_config.max_pending = bounded_size(frontier_json, "max_pending", 4096, 10000);
        frontier_config.max_inflight = bounded_size(frontier_json, "max_inflight", 32, 128);
        frontier_config.max_unique_urls = bounded_size(frontier_json, "max_unique_urls", 10000, 10000);
        frontier_config.max_depth = bounded_size(frontier_json, "max_depth", 2, 16);
        frontier_config.max_links_per_page = bounded_size(frontier_json, "max_links_per_page", 128, 128);
        frontier_config.max_attempts = static_cast<std::uint8_t>(bounded_size(frontier_json, "max_attempts", 3, 8));
        frontier_config.lease_ttl = std::chrono::milliseconds(
            bounded_size(frontier_json, "lease_ttl_ms", 30000, 3600000));
        frontier_config.per_domain_delay = std::chrono::milliseconds(
            bounded_size(frontier_json, "per_domain_delay_ms", 500, 60000));
        frontier_config.max_total_bytes = bounded_size(
            frontier_json, "max_total_bytes", 64U * 1024U * 1024U, 512U * 1024U * 1024U);
        CrawlFrontier frontier(frontier_config);

        const auto& tls = obj(root.at("tls"), "tls");
        CrawlFrontierHttpServerConfig server_config;
        server_config.bind_address = str(tls, "bind_address");
        const auto port = number(tls, "port", 19444);
        if (port > 65535) throw std::runtime_error("TLS port is out of range");
        server_config.port = static_cast<std::uint16_t>(port);
        server_config.server_certificate_chain_file = str(tls, "server_certificate_chain_file");
        server_config.server_private_key_file = str(tls, "server_private_key_file");
        validate_private_key_file(server_config.server_private_key_file);
        server_config.client_ca_file = str(tls, "client_ca_file");
        server_config.connection_workers = bounded_size(tls, "connection_workers", 32, 64);
        server_config.maximum_queued_connections = bounded_size(tls, "maximum_queued_connections", 64, 128);
        server_config.socket_timeout_seconds = static_cast<std::uint32_t>(
            bounded_size(tls, "socket_timeout_seconds", 15, 300));
        server_config.maximum_requests_per_connection = bounded_size(
            tls, "maximum_requests_per_connection", 256, 4096);

        const auto& bindings = arr(root.at("clients"), "clients");
        if (bindings.empty() || bindings.size() > 1024)
            throw std::runtime_error("clients must contain 1..1024 certificate bindings");
        for (const auto& item : bindings) {
            const auto& binding = obj(item, "crawl client binding");
            server_config.clients.push_back({
                str(binding, "certificate_sha256"),
                str(binding, "tenant"),
                str(binding, "worker_id")
            });
        }

        CrawlFrontierHttpServer server(frontier, server_config);
        std::signal(SIGINT, on_signal);
        std::signal(SIGTERM, on_signal);
        std::thread accept_thread([&] { server.run(); });
        std::cout << "authenticated crawl frontier bound to "
                  << server_config.bind_address << ':' << server.local_port()
                  << " with " << server_config.connection_workers
                  << " connection workers\n";
        while (!stop_requested)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        server.stop();
        accept_thread.join();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "crawl_frontier_httpd: " << error.what() << '\n';
        return 1;
    }
}
