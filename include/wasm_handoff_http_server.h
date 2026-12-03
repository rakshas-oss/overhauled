// SPDX-License-Identifier: MIT
#pragma once
#include "wasm_handoff_executor.h"
#include "wasm_handoff_receiver.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace nvlink::broker::wasm_handoff {
struct HandoffClientDomainBinding {
    std::string certificate_sha256; // SHA-256 of the client leaf certificate
    std::string user_domain;
    std::string sender_issuer;
    std::string sender_subject;
    std::string sender_key_id;
};
struct HandoffHttpServerConfig {
    std::string bind_address = "127.0.0.1";
    std::uint16_t port = 19443;
    std::string server_certificate_chain_file;
    std::string server_private_key_file;
    std::string client_ca_file;
    std::vector<HandoffClientDomainBinding> client_domains;
    std::size_t connection_workers = 4;
    std::size_t maximum_queued_connections = 64;
    std::uint32_t socket_timeout_seconds = 15;
    std::size_t maximum_requests_per_connection = 256;
};
class HandoffHttpServer {
public:
    HandoffHttpServer(HandoffReceiver&, const HandoffHttpServerConfig&);
    HandoffHttpServer(const HandoffHttpServer&) = delete;
    HandoffHttpServer& operator=(const HandoffHttpServer&) = delete;
    ~HandoffHttpServer();
    void run(); // blocking accept loop; stop() may be called by another thread
    void stop() noexcept;
    std::uint16_t local_port() const noexcept;
    WasmHandoffExecutor::Snapshot snapshot() const noexcept;
private:
    class Impl;
    std::unique_ptr<Impl> pimpl_;
};
} // namespace nvlink::broker::wasm_handoff
