// SPDX-License-Identifier: MIT
// Linux service bootstrap. Configuration contains private key material and
// must be a regular file owned by the service account with mode 0600.
#include "wasm_handoff_http_server.h"
#include <boost/json.hpp>
#include <algorithm>
#include <array>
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
using namespace nvlink::broker::wasm_handoff;
namespace {
volatile std::sig_atomic_t stop_requested = 0;
void on_signal(int) { stop_requested = 1; }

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
        const auto n = ::read(fd, &content[offset], content.size() - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            ::close(fd);
            throw std::runtime_error("could not read complete configuration");
        }
        offset += static_cast<std::size_t>(n);
    }
    ::close(fd);
    return content;
}
const json::object& obj(const json::value& v, const char* name) {
    if (!v.is_object()) throw std::runtime_error(std::string(name) + " must be an object");
    return v.as_object();
}
const json::array& arr(const json::value& v, const char* name) {
    if (!v.is_array()) throw std::runtime_error(std::string(name) + " must be an array");
    return v.as_array();
}
std::string str(const json::object& o, const char* key) {
    const auto it = o.find(key);
    if (it == o.end() || !it->value().is_string() || it->value().as_string().empty())
        throw std::runtime_error(std::string("missing or invalid string: ") + key);
    return std::string(it->value().as_string().data(), it->value().as_string().size());
}
std::uint64_t number(const json::object& o, const char* key, std::uint64_t fallback) {
    const auto it = o.find(key);
    if (it == o.end()) return fallback;
    if (it->value().is_uint64()) return it->value().as_uint64();
    if (it->value().is_int64() && it->value().as_int64() >= 0)
        return static_cast<std::uint64_t>(it->value().as_int64());
    throw std::runtime_error(std::string("invalid non-negative integer: ") + key);
}
template<std::size_t N>
std::array<std::uint8_t, N> hex_key(const std::string& value, const char* name) {
    if (value.size() != N * 2)
        throw std::runtime_error(std::string(name) + " must be exactly " + std::to_string(N * 2) + " hex characters");
    std::array<std::uint8_t, N> out{};
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < N; ++i) {
        const int hi = nibble(value[2 * i]), lo = nibble(value[2 * i + 1]);
        if (hi < 0 || lo < 0) throw std::runtime_error(std::string(name) + " contains non-hex data");
        out[i] = static_cast<std::uint8_t>((hi << 4) | lo);
    }
    return out;
}
void load_trust(const json::value& value, const char* label,
                const std::string& required_audience, TrustStore& store) {
    const auto& keys = arr(value, label);
    if (keys.empty() || keys.size() > 1024)
        throw std::runtime_error(std::string(label) + " must contain 1..1024 keys");
    for (const auto& item : keys) {
        const auto& key = obj(item, label);
        const auto audience = str(key, "audience");
        if (audience != required_audience)
            throw std::runtime_error(std::string(label) + " key audience does not match configured contract");
        TrustedKey trusted;
        trusted.public_key = hex_key<32>(str(key, "public_key"), "public_key");
        trusted.issuer = str(key, "issuer");
        trusted.subject = str(key, "subject");
        trusted.audience = audience;
        if (!store.add(str(key, "key_id"), std::move(trusted)))
            throw std::runtime_error(std::string("duplicate or invalid key in ") + label);
    }
}
}
int main(int argc, char** argv) {
    try {
        if (argc != 2) {
            std::cerr << "usage: wasm_handoff_httpd <protected-config.json>\n";
            return 2;
        }
        const auto document = json::parse(read_protected_config(argv[1]));
        const auto& root = obj(document, "configuration");
        TrustStore sender_trust, publisher_trust;
        load_trust(root.at("sender_keys"), "sender_keys", "overhauled", sender_trust);
        load_trust(root.at("publisher_keys"), "publisher_keys",
                   "wasm-artifact-publisher", publisher_trust);

        const auto& receipt = obj(root.at("receipt_signer"), "receipt_signer");
        auto private_key = hex_key<32>(str(receipt, "private_key"), "receipt private key");
        Ed25519Signer receipt_signer(str(receipt, "key_id"), str(receipt, "issuer"),
                                     str(receipt, "subject"), private_key);
        std::fill(private_key.begin(), private_key.end(), 0);

        const auto& tls = obj(root.at("tls"), "tls");
        HandoffHttpServerConfig server_config;
        server_config.bind_address = str(tls, "bind_address");
        const auto port = number(tls, "port", 19443);
        if (port > 65535) throw std::runtime_error("TLS port is out of range");
        server_config.port = static_cast<std::uint16_t>(port);
        server_config.server_certificate_chain_file = str(tls, "server_certificate_chain_file");
        server_config.server_private_key_file = str(tls, "server_private_key_file");
        server_config.client_ca_file = str(tls, "client_ca_file");
        server_config.connection_workers = static_cast<std::size_t>(number(tls, "connection_workers", 4));
        server_config.maximum_queued_connections = static_cast<std::size_t>(number(tls, "maximum_queued_connections", 32));

        const auto& bindings = arr(root.at("client_domains"), "client_domains");
        if (bindings.empty() || bindings.size() > 1024)
            throw std::runtime_error("client_domains must contain 1..1024 bindings");
        for (const auto& item : bindings) {
            const auto& binding = obj(item, "client domain binding");
            server_config.client_domains.push_back({
                str(binding, "certificate_sha256"), str(binding, "user_domain"),
                str(binding, "sender_issuer"), str(binding, "sender_subject"),
                str(binding, "sender_key_id")});
        }

        ReplayGuard replay(65536, str(root, "replay_journal"));
        HandoffPolicy policy;
        // Runtime activation is intentionally absent and therefore fails closed.
        policy.wasmtime_available = false;
        policy.allow_trusted_shared_store_workloads = false;
        HandoffReceiver receiver(sender_trust, publisher_trust, replay, policy, receipt_signer);
        HandoffHttpServer server(receiver, server_config);

        std::signal(SIGINT, on_signal);
        std::signal(SIGTERM, on_signal);
        std::thread accept_thread([&] { server.run(); });
        std::cout << "authenticated WASM handoff listener bound to "
                  << server_config.bind_address << ':' << server.local_port() << '\n';
        while (!stop_requested) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        server.stop();
        accept_thread.join();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "wasm_handoff_httpd: " << e.what() << '\n';
        return 1;
    }
}
