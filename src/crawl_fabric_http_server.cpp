// SPDX-License-Identifier: MIT
#include "crawl_fabric_http_server.h"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/json.hpp>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <sys/time.h>
#endif

namespace nvlink::crawler {
namespace {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace json = boost::json;
namespace ssl = asio::ssl;
using tcp = asio::ip::tcp;
using TlsStream = ssl::stream<tcp::socket>;

constexpr char kContract[] = "crawl-fabric/1";
constexpr std::size_t kHeaderLimit = 16U * 1024U;
constexpr std::size_t kBodyLimit = 64U * 1024U;

[[noreturn]] void invalid(const std::string& message) {
    throw std::runtime_error(message);
}
const json::value& required(const json::object& object, const char* key) {
    auto it = object.find(key);
    if (it == object.end()) invalid(std::string("missing field: ") + key);
    return it->value();
}
std::string string_value(const json::value& value, const char* name,
                         std::size_t maximum) {
    if (!value.is_string()) invalid(std::string(name) + " must be a string");
    const auto& text = value.as_string();
    if (text.empty() || text.size() > maximum)
        invalid(std::string(name) + " is empty or exceeds its limit");
    return std::string(text.data(), text.size());
}
std::string string_field(const json::object& object, const char* key,
                         std::size_t maximum) {
    return string_value(required(object, key), key, maximum);
}
std::uint64_t unsigned_value(const json::value& value, const char* name) {
    if (value.is_uint64()) return value.as_uint64();
    if (value.is_int64() && value.as_int64() >= 0)
        return static_cast<std::uint64_t>(value.as_int64());
    invalid(std::string(name) + " must be a non-negative integer");
}
std::uint64_t unsigned_field(const json::object& object, const char* key) {
    return unsigned_value(required(object, key), key);
}
bool bool_field(const json::object& object, const char* key) {
    const auto& value = required(object, key);
    if (!value.is_bool()) invalid(std::string(key) + " must be a boolean");
    return value.as_bool();
}
void check_keys(const json::object& object,
                std::initializer_list<const char*> required_keys,
                std::initializer_list<const char*> optional_keys = {}) {
    std::map<std::string, bool> allowed;
    for (const char* key : required_keys) {
        allowed.emplace(key, true);
        if (object.find(key) == object.end())
            invalid(std::string("missing field: ") + key);
    }
    for (const char* key : optional_keys) allowed.emplace(key, true);
    for (const auto& item : object) {
        const std::string key(item.key().data(), item.key().size());
        if (allowed.find(key) == allowed.end())
            invalid(std::string("unexpected field: ") + key);
    }
}
const json::object& object_value(const json::value& value, const char* name) {
    if (!value.is_object()) invalid(std::string(name) + " must be an object");
    return value.as_object();
}
const json::array& arr_value(const json::value& value, const char* name) {
    if (!value.is_array()) invalid(std::string(name) + " must be an array");
    return value.as_array();
}
std::string normalize_fingerprint(const std::string& input) {
    std::string result;
    result.reserve(input.size());
    for (char ch : input) {
        if (ch == ':') continue;
        const auto c = static_cast<unsigned char>(ch);
        if (!std::isxdigit(c)) invalid("client fingerprint must be SHA-256 hex");
        result.push_back(static_cast<char>(std::tolower(c)));
    }
    if (result.size() != 64) invalid("client fingerprint must contain 64 hex digits");
    return result;
}
bool valid_principal(const std::string& value) {
    return !value.empty() && value.size() <= 128 &&
        std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        });
}
std::string peer_fingerprint(SSL* handle) {
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    X509* certificate = SSL_get1_peer_certificate(handle);
#else
    X509* certificate = SSL_get_peer_certificate(handle);
#endif
    if (!certificate) invalid("TLS peer supplied no client certificate");
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int length = 0;
    const int ok = X509_digest(certificate, EVP_sha256(), digest.data(), &length);
    X509_free(certificate);
    if (ok != 1 || length != 32) invalid("client certificate fingerprint failed");
    static constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (unsigned int i = 0; i < length; ++i) {
        result.push_back(hex[digest[i] >> 4]);
        result.push_back(hex[digest[i] & 0x0f]);
    }
    return result;
}
void set_socket_timeouts(tcp::socket& socket, std::uint32_t seconds) {
    const auto native = socket.native_handle();
#ifdef _WIN32
    const DWORD milliseconds = static_cast<DWORD>(seconds * 1000U);
    if (::setsockopt(native, SOL_SOCKET, SO_RCVTIMEO,
            reinterpret_cast<const char*>(&milliseconds), sizeof(milliseconds)) != 0 ||
        ::setsockopt(native, SOL_SOCKET, SO_SNDTIMEO,
            reinterpret_cast<const char*>(&milliseconds), sizeof(milliseconds)) != 0)
        invalid("could not configure crawler TLS socket timeout");
#else
    const timeval timeout{static_cast<time_t>(seconds), 0};
    if (::setsockopt(native, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 ||
        ::setsockopt(native, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) != 0)
        invalid("could not configure crawler TLS socket timeout");
#endif
}
http::response<http::string_body> make_response(
    unsigned version, http::status status, std::string body, bool keep_alive) {
    http::response<http::string_body> response{status, version};
    response.set(http::field::server, "Overhauled-Crawl-Fabric");
    response.set(http::field::content_type, "application/json");
    response.keep_alive(keep_alive);
    response.body() = std::move(body);
    response.prepare_payload();
    return response;
}
std::string serialize_lease(const CrawlLease& lease) {
    json::object value;
    value["url"] = lease.url;
    value["depth"] = lease.depth;
    value["worker_id"] = lease.worker_id;
    value["attempt"] = lease.attempt;
    value["lease_token"] = lease.lease_token;
    return json::serialize(value);
}
CrawlLease parse_lease(const json::object& object) {
    check_keys(object, {"url", "depth", "worker_id", "attempt", "lease_token"});
    const auto depth = unsigned_field(object, "depth");
    const auto attempt = unsigned_field(object, "attempt");
    if (depth > 16 || attempt == 0 || attempt > 8)
        invalid("lease depth or attempt exceeds bounds");
    return CrawlLease{
        string_field(object, "url", 4096),
        static_cast<std::size_t>(depth),
        string_field(object, "worker_id", 128),
        static_cast<std::uint8_t>(attempt),
        string_field(object, "lease_token", 128)
    };
}
std::string json_error(const char* code) {
    json::object body;
    body["error"] = code;
    return json::serialize(body);
}
} // namespace

class CrawlFrontierHttpServer::Impl {
public:
    Impl(CrawlFrontier& value, const CrawlFrontierHttpServerConfig& config)
        : frontier(value), cfg(config), tls(ssl::context::tls_server), acceptor(io) {
        if (cfg.bind_address.empty() || cfg.server_certificate_chain_file.empty() ||
            cfg.server_private_key_file.empty() || cfg.client_ca_file.empty() ||
            cfg.clients.empty() || cfg.connection_workers == 0 ||
            cfg.connection_workers > 64 || cfg.maximum_queued_connections == 0 ||
            cfg.maximum_queued_connections > 128 || cfg.socket_timeout_seconds == 0 ||
            cfg.socket_timeout_seconds > 300 || cfg.maximum_requests_per_connection == 0 ||
            cfg.maximum_requests_per_connection > 4096)
            invalid("crawl-frontier HTTP server configuration is outside bounds");

        std::string tenant;
        std::set<std::string> worker_ids;
        for (const auto& client : cfg.clients) {
            const auto fingerprint = normalize_fingerprint(client.certificate_sha256);
            if (!valid_principal(client.tenant) || !valid_principal(client.worker_id))
                invalid("crawl client tenant or worker ID is invalid");
            if (tenant.empty()) tenant = client.tenant;
            else if (tenant != client.tenant)
                invalid("one crawl frontier HTTP server may serve only one tenant");
            if (!worker_ids.insert(client.worker_id).second)
                invalid("a crawl worker ID may be bound to only one client certificate");
            if (!clients.emplace(fingerprint, client).second)
                invalid("duplicate crawl client certificate fingerprint");
        }
        tls.set_options(ssl::context::default_workarounds |
                        ssl::context::no_sslv2 | ssl::context::no_sslv3);
        if (SSL_CTX_set_min_proto_version(tls.native_handle(), TLS1_3_VERSION) != 1)
            invalid("could not require TLS 1.3");
        tls.use_certificate_chain_file(cfg.server_certificate_chain_file);
        tls.use_private_key_file(cfg.server_private_key_file, ssl::context::pem);
        if (SSL_CTX_check_private_key(tls.native_handle()) != 1)
            invalid("server certificate and private key do not match");
        tls.load_verify_file(cfg.client_ca_file);
        tls.set_verify_mode(ssl::verify_peer | ssl::verify_fail_if_no_peer_cert);
        tls.set_verify_depth(4);

        const auto address = asio::ip::make_address(cfg.bind_address);
        acceptor.open(address.is_v6() ? tcp::v6() : tcp::v4());
        acceptor.set_option(asio::socket_base::reuse_address(true));
        if (address.is_v6()) acceptor.set_option(asio::ip::v6_only(true));
        acceptor.bind(tcp::endpoint(address, cfg.port));
        acceptor.listen(asio::socket_base::max_listen_connections);
        bound_port = acceptor.local_endpoint().port();
    }

    void run() {
        bool expected = false;
        if (!running.compare_exchange_strong(expected, true))
            invalid("crawl-frontier accept loop is already running");

        worker_threads.reserve(cfg.connection_workers);
        for (std::size_t i = 0; i < cfg.connection_workers; ++i)
            worker_threads.emplace_back([this] { worker_loop(); });

        boost::system::error_code mode_error;
        acceptor.non_blocking(true, mode_error);
        if (mode_error) {
            stopping.store(true);
            queue_changed.notify_all();
            for (auto& thread : worker_threads) if (thread.joinable()) thread.join();
            worker_threads.clear();
            running.store(false);
            invalid("could not enable non-blocking crawl-frontier acceptor");
        }

        while (!stopping.load()) {
            tcp::socket socket(io);
            boost::system::error_code ec;
            acceptor.accept(socket, ec);
            if (ec) {
                if (stopping.load() || ec == asio::error::operation_aborted ||
                    ec == asio::error::bad_descriptor) break;
                if (ec == asio::error::would_block || ec == asio::error::try_again) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
                if (ec == asio::error::interrupted || ec == asio::error::connection_aborted)
                    continue;
                break;
            }
            std::lock_guard<std::mutex> lock(queue_mutex);
            if (pending_sockets.size() >= cfg.maximum_queued_connections) {
                boost::system::error_code ignored;
                socket.shutdown(tcp::socket::shutdown_both, ignored);
                socket.close(ignored);
                continue;
            }
            pending_sockets.push_back(std::move(socket));
            queue_changed.notify_one();
        }

        stopping.store(true);
        queue_changed.notify_all();
        for (auto& thread : worker_threads) if (thread.joinable()) thread.join();
        worker_threads.clear();
        running.store(false);
    }

    void stop() noexcept {
        stopping.store(true);
        boost::system::error_code ignored;
        acceptor.cancel(ignored);
        acceptor.close(ignored);
        queue_changed.notify_all();
    }

    void worker_loop() noexcept {
        for (;;) {
            tcp::socket socket(io);
            {
                std::unique_lock<std::mutex> lock(queue_mutex);
                queue_changed.wait(lock, [this] {
                    return stopping.load() || !pending_sockets.empty();
                });
                if (pending_sockets.empty()) {
                    if (stopping.load()) return;
                    continue;
                }
                socket = std::move(pending_sockets.front());
                pending_sockets.pop_front();
            }
            serve_connection(socket);
        }
    }

    void serve_connection(tcp::socket& socket) noexcept {
        try {
            set_socket_timeouts(socket, cfg.socket_timeout_seconds);
            TlsStream stream(std::move(socket), tls);
            boost::system::error_code ec;
            stream.handshake(ssl::stream_base::server, ec);
            if (ec || SSL_get_verify_result(stream.native_handle()) != X509_V_OK) return;
            const auto fingerprint = peer_fingerprint(stream.native_handle());
            const auto binding = clients.find(fingerprint);
            if (binding == clients.end()) return;
            beast::flat_buffer buffer;

            for (std::size_t n = 0; n < cfg.maximum_requests_per_connection && !stopping.load(); ++n) {
                http::request_parser<http::string_body> parser;
                parser.header_limit(kHeaderLimit);
                parser.body_limit(kBodyLimit);
                http::read_header(stream, buffer, parser, ec);
                if (ec == http::error::end_of_stream || ec == beast::error::timeout ||
                    ec == asio::error::operation_aborted) break;
                if (ec) {
                    write_failure(stream, 11, http::status::bad_request, "malformed_request");
                    break;
                }

                const auto& partial = parser.get();
                const unsigned version = partial.version();
                if (version != 11 || partial.method() != http::verb::post) {
                    write_failure(stream, version, http::status::method_not_allowed, "post_http_1_1_required");
                    break;
                }
                const std::string target(partial.target().data(), partial.target().size());
                if (target != "/v1/crawl-frontier/enqueue" &&
                    target != "/v1/crawl-frontier/enqueue-batch" &&
                    target != "/v1/crawl-frontier/claim" &&
                    target != "/v1/crawl-frontier/complete" &&
                    target != "/v1/crawl-frontier/fail" &&
                    target != "/v1/crawl-frontier/renew" &&
                    target != "/v1/crawl-frontier/snapshot") {
                    write_failure(stream, version, http::status::not_found, "unknown_crawl_frontier_endpoint");
                    break;
                }
                const auto domain = partial["X-Yukki-Domain"];
                if (std::string(domain.data(), domain.size()) != binding->second.tenant) {
                    write_failure(stream, version, http::status::forbidden, "tenant_mismatch");
                    break;
                }
                const auto contract = partial["X-Crawl-Fabric-Contract"];
                if (std::string(contract.data(), contract.size()) != kContract) {
                    write_failure(stream, version, http::status::bad_request, "contract_mismatch");
                    break;
                }
                const auto content_type = partial[http::field::content_type];
                if (std::string(content_type.data(), content_type.size()) != "application/json") {
                    write_failure(stream, version, http::status::unsupported_media_type, "json_required");
                    break;
                }
                if (partial.find(http::field::transfer_encoding) != partial.end() ||
                    partial.find(http::field::expect) != partial.end()) {
                    write_failure(stream, version, http::status::bad_request, "chunked_or_expect_not_supported");
                    break;
                }
                const auto length_header = partial[http::field::content_length];
                if (length_header.empty()) {
                    write_failure(stream, version, http::status::length_required, "content_length_required");
                    break;
                }
                std::uint64_t declared = 0;
                const auto parsed = std::from_chars(length_header.data(),
                    length_header.data() + length_header.size(), declared);
                if (parsed.ec != std::errc{} || parsed.ptr != length_header.data() + length_header.size() ||
                    declared == 0 || declared > kBodyLimit) {
                    write_failure(stream, version, http::status::payload_too_large, "body_limit_exceeded");
                    break;
                }
                const auto encoding = partial[http::field::content_encoding];
                if (!encoding.empty() && encoding != "identity") {
                    write_failure(stream, version, http::status::unsupported_media_type, "content_encoding_unsupported");
                    break;
                }

                http::read(stream, buffer, parser, ec);
                if (ec) {
                    write_failure(stream, version, http::status::bad_request, "incomplete_body");
                    break;
                }
                const auto& request = parser.get();
                const bool keep_alive = request.keep_alive() &&
                    n + 1U < cfg.maximum_requests_per_connection;
                try {
                    const auto parsed_json = json::parse(request.body());
                    const auto& body = object_value(parsed_json, "request");
                    const auto operation = handle_request(target, body, binding->second.worker_id);
                    auto response = make_response(version, operation.status,
                                                   operation.body, keep_alive);
                    http::write(stream, response, ec);
                    if (ec || !keep_alive) break;
                } catch (const std::exception&) {
                    write_failure(stream, version, http::status::bad_request, "invalid_crawl_frontier_request");
                    break;
                } catch (...) {
                    write_failure(stream, version, http::status::internal_server_error, "crawl_frontier_failure");
                    break;
                }
            }
            stream.shutdown(ec);
        } catch (...) {
            // A failed TLS session or invalid peer cannot terminate the worker pool.
        }
    }

    struct OperationResult {
        http::status status{http::status::ok};
        std::string body{"{}"};
    };

    OperationResult handle_request(const std::string& target,
                                   const json::object& object,
                                   const std::string& worker_id) {
        if (target == "/v1/crawl-frontier/enqueue" ||
            target == "/v1/crawl-frontier/enqueue-batch") {
            const bool batch = target == "/v1/crawl-frontier/enqueue-batch";
            if (batch) {
                check_keys(object, {"contract", "urls", "depth"});
            } else {
                check_keys(object, {"contract", "url", "depth"});
            }
            if (string_field(object, "contract", 64) != kContract) invalid("contract_mismatch");
            const auto depth = unsigned_field(object, "depth");
            if (depth > 16) invalid("depth_limit");
            std::vector<std::string> urls;
            if (batch) {
                const auto& values = arr_value(required(object, "urls"), "urls");
                if (values.empty() || values.size() > 8)
                    invalid("batch must contain 1..8 URLs");
                urls.reserve(values.size());
                for (const auto& value : values) {
                    if (!value.is_string() || value.as_string().empty() ||
                        value.as_string().size() > 4096)
                        invalid("batch URL is empty or exceeds its limit");
                    urls.emplace_back(value.as_string().data(), value.as_string().size());
                }
            } else {
                urls.push_back(string_field(object, "url", 4096));
            }
            std::size_t accepted = 0;
            std::size_t duplicates = 0;
            const auto result = frontier.enqueue_batch(
                urls, static_cast<std::size_t>(depth), &accepted, &duplicates);
            json::object body;
            if (result == CrawlFrontierResult::Accepted) {
                body["accepted"] = accepted;
                body["duplicates"] = duplicates;
                return {http::status::ok, json::serialize(body)};
            }
            body["error"] = result == CrawlFrontierResult::QueueFull ? "queue_full" :
                result == CrawlFrontierResult::UniqueUrlLimit ? "unique_url_limit" :
                result == CrawlFrontierResult::DepthLimit ? "depth_limit" : "invalid_url";
            const auto status = result == CrawlFrontierResult::QueueFull ||
                                result == CrawlFrontierResult::UniqueUrlLimit
                ? http::status::too_many_requests : http::status::bad_request;
            return {status, json::serialize(body)};
        }

        if (target == "/v1/crawl-frontier/claim") {
            check_keys(object, {"contract", "wait_ms"});
            if (string_field(object, "contract", 64) != kContract) invalid("contract_mismatch");
            const auto wait_ms = unsigned_field(object, "wait_ms");
            if (wait_ms > 5000) invalid("wait_ms_limit");
            const auto lease = frontier.claim(worker_id,
                std::chrono::milliseconds(static_cast<std::int64_t>(wait_ms)));
            json::object body;
            if (lease) {
                body["lease"] = json::parse(serialize_lease(*lease));
                body["done"] = false;
            } else {
                body["lease"] = nullptr;
                const auto snapshot = frontier.snapshot();
                body["done"] = snapshot.pending == 0 && snapshot.inflight == 0;
            }
            return {http::status::ok, json::serialize(body)};
        }

        if (target == "/v1/crawl-frontier/snapshot") {
            check_keys(object, {"contract"});
            if (string_field(object, "contract", 64) != kContract) invalid("contract_mismatch");
            const auto snapshot = frontier.snapshot();
            json::object body;
            body["pending"] = snapshot.pending;
            body["inflight"] = snapshot.inflight;
            body["completed"] = snapshot.completed;
            body["failed"] = snapshot.failed;
            body["tracked_urls"] = snapshot.tracked_urls;
            return {http::status::ok, json::serialize(body)};
        }

        const bool is_fail = target == "/v1/crawl-frontier/fail";
        check_keys(object, is_fail
            ? std::initializer_list<const char*>{"contract", "lease", "retryable"}
            : std::initializer_list<const char*>{"contract", "lease"});
        if (string_field(object, "contract", 64) != kContract) invalid("contract_mismatch");
        auto lease = parse_lease(object_value(required(object, "lease"), "lease"));
        if (lease.worker_id != worker_id) {
            return {http::status::forbidden, json_error("worker_identity_mismatch")};
        }
        CrawlFrontierResult result = CrawlFrontierResult::InvalidLease;
        if (target == "/v1/crawl-frontier/complete") result = frontier.complete(lease);
        else if (target == "/v1/crawl-frontier/fail")
            result = frontier.fail(lease, bool_field(object, "retryable"));
        else if (target == "/v1/crawl-frontier/renew") result = frontier.renew(lease);
        if (result != CrawlFrontierResult::Accepted)
            return {http::status::conflict, json_error("lease_rejected")};
        return {http::status::ok, "{\"accepted\":true}"};
    }

    void write_failure(TlsStream& stream, unsigned version,
                       http::status status, const char* code) noexcept {
        try {
            boost::system::error_code ec;
            auto response = make_response(version, status, json_error(code), false);
            http::write(stream, response, ec);
        } catch (...) {}
    }

    CrawlFrontier& frontier;
    CrawlFrontierHttpServerConfig cfg;
    asio::io_context io;
    ssl::context tls;
    tcp::acceptor acceptor;
    std::map<std::string, CrawlClientBinding> clients;
    std::mutex queue_mutex;
    std::condition_variable queue_changed;
    std::deque<tcp::socket> pending_sockets;
    std::vector<std::thread> worker_threads;
    std::atomic<bool> stopping{false};
    std::atomic<bool> running{false};
    std::uint16_t bound_port{0};
};

CrawlFrontierHttpServer::CrawlFrontierHttpServer(
    CrawlFrontier& frontier, const CrawlFrontierHttpServerConfig& config)
    : impl_(std::make_unique<Impl>(frontier, config)) {}
CrawlFrontierHttpServer::~CrawlFrontierHttpServer() { stop(); }
void CrawlFrontierHttpServer::run() { impl_->run(); }
void CrawlFrontierHttpServer::stop() noexcept {
    if (impl_) impl_->stop();
}
std::uint16_t CrawlFrontierHttpServer::local_port() const noexcept {
    return impl_ ? impl_->bound_port : 0;
}

} // namespace nvlink::crawler
