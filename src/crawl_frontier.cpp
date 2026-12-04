// SPDX-License-Identifier: MIT
// Overhauled-owned bounded distributed crawler frontier.
#include "crawl_frontier.h"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/json.hpp>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <queue>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#endif

namespace nvlink::broker::crawl {
namespace {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace json = boost::json;
namespace ssl = asio::ssl;
using tcp = asio::ip::tcp;
using Clock = std::chrono::steady_clock;
using TlsStream = ssl::stream<tcp::socket>;

constexpr char kContract[] = "crawl-fabric/1";
constexpr std::size_t kMaxDomains = 256, kMaxUrlBytes = 4096;
constexpr std::size_t kMaxPending = 10000, kMaxInflight = 128;
constexpr std::size_t kMaxUniqueUrls = 10000, kMaxDepth = 16;
constexpr std::size_t kMaxBatch = 8, kHeaderLimit = 16 * 1024, kBodyLimit = 64 * 1024;

[[noreturn]] void invalid(const std::string& message) { throw std::runtime_error(message); }

bool valid_principal(const std::string& value) {
    return !value.empty() && value.size() <= 128 &&
        std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return std::isalnum(c) || c == '.' || c == '_' || c == '-';
        });
}

bool valid_dns_name(const std::string& host) {
    if (host.empty() || host.size() > 253 || host.front() == '.' || host.back() == '.') return false;
    std::size_t begin = 0;
    while (begin < host.size()) {
        const auto dot = host.find('.', begin);
        const auto end = dot == std::string::npos ? host.size() : dot;
        if (end == begin || end - begin > 63 || host[begin] == '-' || host[end - 1] == '-') return false;
        for (std::size_t i = begin; i < end; ++i) {
            const unsigned char c = static_cast<unsigned char>(host[i]);
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
        }
        if (dot == std::string::npos) break;
        begin = dot + 1;
    }
    in_addr address{};
#ifdef _WIN32
    return ::InetPtonA(AF_INET, host.c_str(), &address) != 1;
#else
    return ::inet_pton(AF_INET, host.c_str(), &address) != 1;
#endif
}

bool domain_allowed(const std::vector<std::string>& allowed, const std::string& host) {
    return std::any_of(allowed.begin(), allowed.end(), [&](const std::string& domain) {
        return host == domain || (host.size() > domain.size() &&
            host.compare(host.size() - domain.size(), domain.size(), domain) == 0 &&
            host[host.size() - domain.size() - 1] == '.');
    });
}

std::pair<std::string, std::string> normalize_url(
    const std::vector<std::string>& allowed, const std::string& input) {
    if (input.empty() || input.size() > kMaxUrlBytes) invalid("invalid_url");
    const auto scheme_end = input.find("://");
    if (scheme_end == std::string::npos) invalid("invalid_url");
    std::string scheme = input.substr(0, scheme_end);
    std::transform(scheme.begin(), scheme.end(), scheme.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (scheme != "http" && scheme != "https") invalid("invalid_url");
    const auto authority_start = scheme_end + 3;
    const auto authority_end = input.find_first_of("/?#", authority_start);
    std::string authority = input.substr(authority_start,
        authority_end == std::string::npos ? std::string::npos : authority_end - authority_start);
    if (authority.empty() || authority.find('@') != std::string::npos ||
        authority.find('[') != std::string::npos || authority.find(']') != std::string::npos)
        invalid("invalid_url");
    std::string host = authority, port;
    const auto colon = authority.rfind(':');
    if (colon != std::string::npos) {
        host = authority.substr(0, colon);
        port = authority.substr(colon + 1);
        if (port.empty() || !std::all_of(port.begin(), port.end(),
                [](unsigned char c) { return c >= '0' && c <= '9'; })) invalid("invalid_url");
        unsigned long number = 0;
        try { number = std::stoul(port); } catch (...) { invalid("invalid_url"); }
        if (!number || number > 65535) invalid("invalid_url");
        if ((scheme == "http" && number == 80) || (scheme == "https" && number == 443)) port.clear();
    }
    std::transform(host.begin(), host.end(), host.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!valid_dns_name(host) || !domain_allowed(allowed, host)) invalid("invalid_url");
    std::string suffix = authority_end == std::string::npos ? "/" : input.substr(authority_end);
    const auto fragment = suffix.find('#');
    if (fragment != std::string::npos) suffix.erase(fragment);
    if (suffix.empty() || suffix.front() == '?') suffix.insert(suffix.begin(), '/');
    std::string normalized = scheme + "://" + host;
    if (!port.empty()) normalized += ":" + port;
    normalized += suffix;
    if (normalized.size() > kMaxUrlBytes) invalid("invalid_url");
    return {normalized, host};
}

std::string random_lease_token() {
    std::array<unsigned char, 16> bytes{};
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) invalid("lease_token_generation_failed");
    static constexpr char hex[] = "0123456789abcdef";
    std::string token;
    token.reserve(32);
    for (unsigned char byte : bytes) {
        token.push_back(hex[byte >> 4]);
        token.push_back(hex[byte & 0x0f]);
    }
    return token;
}

std::string normalize_fingerprint(const std::string& input) {
    std::string result;
    for (char ch : input) {
        if (ch == ':') continue;
        const auto c = static_cast<unsigned char>(ch);
        if (!std::isxdigit(c)) invalid("client certificate fingerprint must be SHA-256 hex");
        result.push_back(static_cast<char>(std::tolower(c)));
    }
    if (result.size() != 64) invalid("client certificate fingerprint must contain 64 hex digits");
    return result;
}

std::string peer_fingerprint(SSL* handle) {
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    X509* certificate = SSL_get1_peer_certificate(handle);
#else
    X509* certificate = SSL_get_peer_certificate(handle);
#endif
    if (!certificate) invalid("TLS peer did not provide a client certificate");
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int length = 0;
    const int ok = X509_digest(certificate, EVP_sha256(), digest.data(), &length);
    X509_free(certificate);
    if (ok != 1 || length != 32) invalid("could not fingerprint TLS client certificate");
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
    const DWORD ms = static_cast<DWORD>(seconds * 1000U);
    if (::setsockopt(native, SOL_SOCKET, SO_RCVTIMEO,
            reinterpret_cast<const char*>(&ms), sizeof(ms)) != 0 ||
        ::setsockopt(native, SOL_SOCKET, SO_SNDTIMEO,
            reinterpret_cast<const char*>(&ms), sizeof(ms)) != 0)
        invalid("could not configure TLS socket timeouts");
#else
    const timeval timeout{static_cast<time_t>(seconds), 0};
    if (::setsockopt(native, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 ||
        ::setsockopt(native, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) != 0)
        invalid("could not configure TLS socket timeouts");
#endif
}

const json::value& required(const json::object& object, const char* key) {
    auto it = object.find(key);
    if (it == object.end()) invalid(std::string("missing field: ") + key);
    return it->value();
}

std::string string_value(const json::value& value, const char* name,
                         std::size_t maximum, bool allow_empty = false) {
    if (!value.is_string()) invalid(std::string(name) + " must be a string");
    const auto& text = value.as_string();
    if (text.size() > maximum || (!allow_empty && text.empty()))
        invalid(std::string(name) + " is empty or exceeds its size limit");
    return std::string(text.data(), text.size());
}

std::uint64_t unsigned_value(const json::value& value, const char* name) {
    if (value.is_uint64()) return value.as_uint64();
    if (value.is_int64() && value.as_int64() >= 0) return static_cast<std::uint64_t>(value.as_int64());
    invalid(std::string(name) + " must be a non-negative integer");
}

void check_keys(const json::object& object, std::initializer_list<const char*> keys) {
    std::set<std::string> allowed;
    for (const char* key : keys) {
        allowed.emplace(key);
        if (object.find(key) == object.end()) invalid(std::string("missing field: ") + key);
    }
    for (const auto& item : object) {
        const std::string key(item.key().data(), item.key().size());
        if (!allowed.count(key)) invalid(std::string("unexpected field: ") + key);
    }
}

void check_contract(const json::object& object) {
    if (string_value(required(object, "contract"), "contract", 64) != kContract)
        invalid("contract_mismatch");
}

CrawlFrontierLease parse_lease(const json::value& value) {
    if (!value.is_object()) invalid("lease_must_be_object");
    const auto& object = value.as_object();
    check_keys(object, {"url", "depth", "worker_id", "attempt", "lease_token"});
    CrawlFrontierLease lease;
    lease.url = string_value(required(object, "url"), "url", kMaxUrlBytes);
    const auto depth = unsigned_value(required(object, "depth"), "depth");
    const auto attempt = unsigned_value(required(object, "attempt"), "attempt");
    if (depth > kMaxDepth || attempt == 0 || attempt > 8) invalid("lease_fields_out_of_range");
    lease.depth = static_cast<std::size_t>(depth);
    lease.worker_id = string_value(required(object, "worker_id"), "worker_id", 128);
    lease.attempt = static_cast<std::uint8_t>(attempt);
    lease.lease_token = string_value(required(object, "lease_token"), "lease_token", 64);
    return lease;
}

json::object serialize_lease(const CrawlFrontierLease& lease) {
    json::object value;
    value["url"] = lease.url;
    value["depth"] = lease.depth;
    value["worker_id"] = lease.worker_id;
    value["attempt"] = static_cast<unsigned>(lease.attempt);
    value["lease_token"] = lease.lease_token;
    return value;
}

json::object accepted_response() {
    json::object value;
    value["accepted"] = true;
    return value;
}

std::string error_body(const std::string& message) {
    json::object value;
    value["error"] = message;
    return json::serialize(value);
}

http::response<http::string_body> make_response(
    unsigned version, http::status status, std::string body, bool keep_alive) {
    http::response<http::string_body> response{status, version};
    response.set(http::field::server, "Overhauled-Crawl-Frontier");
    response.set(http::field::content_type, "application/json");
    response.keep_alive(keep_alive);
    response.body() = std::move(body);
    response.prepare_payload();
    return response;
}

void write_error(TlsStream& stream, unsigned version, http::status status,
                 const std::string& message, bool keep_alive) {
    boost::system::error_code ec;
    auto response = make_response(version, status, error_body(message), keep_alive);
    http::write(stream, response, ec);
}

} // namespace

class CrawlFrontierCoordinator::Impl {
public:
    explicit Impl(CrawlFrontierConfig input) : config(std::move(input)) {
        if (config.allowed_domains.empty() || config.allowed_domains.size() > kMaxDomains ||
            config.max_pending == 0 || config.max_pending > kMaxPending ||
            config.max_inflight == 0 || config.max_inflight > kMaxInflight ||
            config.max_unique_urls == 0 || config.max_unique_urls > kMaxUniqueUrls ||
            config.max_depth > kMaxDepth ||
            config.max_links_per_page == 0 || config.max_links_per_page > kMaxLinksPerPage ||
            config.max_attempts == 0 || config.max_attempts > 8 ||
            config.lease_ttl < std::chrono::milliseconds(250) ||
            config.lease_ttl > std::chrono::hours(1) ||
            config.per_domain_delay < std::chrono::milliseconds(100))
            invalid("crawl frontier configuration is outside bounded limits");

        for (auto& domain : config.allowed_domains) {
            std::transform(domain.begin(), domain.end(), domain.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (!valid_dns_name(domain)) invalid("invalid allowed DNS domain");
        }
        std::sort(config.allowed_domains.begin(), config.allowed_domains.end());
        config.allowed_domains.erase(
            std::unique(config.allowed_domains.begin(), config.allowed_domains.end()),
            config.allowed_domains.end());
    }

    enum class Status { Pending, Leased, Complete, Failed };
    struct Entry {
        std::string host;
        std::size_t depth = 0;
        std::uint8_t attempts = 0;
        Status status = Status::Pending;
        std::string token;
    };
    struct LeaseState {
        std::string url;
        std::string worker;
        Clock::time_point expires;
    };

    void reap_expired(Clock::time_point now) {
        std::vector<std::string> expired;
        for (const auto& item : leases)
            if (item.second.expires <= now) expired.push_back(item.first);
        for (const auto& token : expired) {
            auto current = leases.find(token);
            if (current == leases.end()) continue;
            const std::string url = current->second.url;
            leases.erase(current);
            auto found = entries.find(url);
            if (found == entries.end() || found->second.token != token) continue;
            auto& entry = found->second;
            entry.token.clear();
            if (entry.attempts < config.max_attempts && pending.size() < config.max_pending) {
                entry.status = Status::Pending;
                pending.push_back(url);
            } else entry.status = Status::Failed;
        }
        if (!expired.empty()) changed.notify_all();
    }

    std::optional<Clock::time_point> next_wakeup(Clock::time_point now) const {
        std::optional<Clock::time_point> next;
        for (const auto& item : leases)
            if (!next || item.second.expires < *next) next = item.second.expires;
        if (leases.size() < config.max_inflight) {
            for (const auto& url : pending) {
                const auto entry = entries.find(url);
                if (entry == entries.end()) continue;
                const auto host = next_domain.find(entry->second.host);
                const auto candidate = host == next_domain.end() ? now : host->second;
                if (!next || candidate < *next) next = candidate;
            }
        }
        return next;
    }

    std::optional<CrawlFrontierLease> take_eligible(
        const std::string& worker, Clock::time_point now) {
        const auto count = pending.size();
        for (std::size_t i = 0; i < count; ++i) {
            auto url = std::move(pending.front());
            pending.pop_front();
            auto found = entries.find(url);
            if (found == entries.end() || found->second.status != Status::Pending) continue;
            auto& entry = found->second;
            const auto gate = next_domain.find(entry.host);
            if (gate != next_domain.end() && gate->second > now) {
                pending.push_back(std::move(url));
                continue;
            }
            entry.attempts = static_cast<std::uint8_t>(entry.attempts + 1);
            entry.status = Status::Leased;
            entry.token = random_lease_token();
            next_domain[entry.host] = now + config.per_domain_delay;
            leases.emplace(entry.token, LeaseState{url, worker, now + config.lease_ttl});
            return CrawlFrontierLease{
                url, entry.depth, worker, entry.attempts, entry.token};
        }
        return std::nullopt;
    }

    CrawlFrontierConfig config;
    mutable std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::string> pending;
    std::unordered_map<std::string, Entry> entries;
    std::unordered_map<std::string, LeaseState> leases;
    std::unordered_map<std::string, Clock::time_point> next_domain;
};

CrawlFrontierCoordinator::CrawlFrontierCoordinator(CrawlFrontierConfig config)
    : impl_(std::make_unique<Impl>(std::move(config))) {}
CrawlFrontierCoordinator::~CrawlFrontierCoordinator() = default;

CrawlFrontierEnqueueResult CrawlFrontierCoordinator::enqueue_batch(
    const std::vector<std::string>& urls, std::size_t depth) {
    auto& state = *impl_;
    if (urls.empty() || urls.size() > kMaxBatch)
        invalid("invalid_url_batch");
    if (depth > state.config.max_depth) invalid("depth_limit");
    std::vector<std::pair<std::string, std::string>> normalized;
    std::set<std::string> batch_seen;
    std::size_t duplicates = 0;
    for (const auto& url : urls) {
        auto item = normalize_url(state.config.allowed_domains, url);
        if (batch_seen.emplace(item.first).second) normalized.push_back(std::move(item));
        else ++duplicates;
    }

    std::lock_guard<std::mutex> lock(state.mutex);
    std::vector<std::pair<std::string, std::string>> new_items;
    for (auto& item : normalized) {
        if (state.entries.find(item.first) != state.entries.end()) ++duplicates;
        else new_items.push_back(std::move(item));
    }
    if (state.entries.size() + new_items.size() > state.config.max_unique_urls)
        invalid("unique_url_limit");
    if (state.pending.size() + new_items.size() > state.config.max_pending)
        invalid("queue_full");
    for (auto& item : new_items) {
        state.entries.emplace(item.first, Impl::Entry{item.second, depth, 0,
            Impl::Status::Pending, {}});
        state.pending.push_back(item.first);
    }
    const auto accepted = new_items.size();
    if (accepted) state.changed.notify_all();
    return {accepted, duplicates};
}

CrawlFrontierClaim CrawlFrontierCoordinator::claim(
    const std::string& worker_id, std::chrono::milliseconds wait) {
    auto& state = *impl_;
    if (!valid_principal(worker_id)) invalid("invalid_worker");
    if (wait < std::chrono::milliseconds::zero() || wait > std::chrono::seconds(5))
        invalid("invalid_wait");
    const auto deadline = Clock::now() + wait;
    std::unique_lock<std::mutex> lock(state.mutex);
    for (;;) {
        const auto now = Clock::now();
        state.reap_expired(now);
        if (state.leases.size() < state.config.max_inflight) {
            if (auto lease = state.take_eligible(worker_id, now))
                return {std::move(lease), false};
        }
        if (state.pending.empty() && state.leases.empty())
            return {std::nullopt, true};
        if (wait == std::chrono::milliseconds::zero() || now >= deadline)
            return {std::nullopt, false};
        const auto wake = state.next_wakeup(now);
        state.changed.wait_until(lock, wake ? std::min(*wake, deadline) : deadline);
    }
}

bool CrawlFrontierCoordinator::complete(const CrawlFrontierLease& lease) {
    auto& state = *impl_;
    std::lock_guard<std::mutex> lock(state.mutex);
    auto current = state.leases.find(lease.lease_token);
    if (current == state.leases.end() || current->second.url != lease.url ||
        current->second.worker != lease.worker_id || current->second.expires <= Clock::now()) return false;
    auto entry = state.entries.find(lease.url);
    if (entry == state.entries.end() || entry->second.token != lease.lease_token ||
        entry->second.status != Impl::Status::Leased) return false;
    state.leases.erase(current);
    entry->second.status = Impl::Status::Complete;
    entry->second.token.clear();
    state.changed.notify_all();
    return true;
}

bool CrawlFrontierCoordinator::fail(const CrawlFrontierLease& lease, bool retryable) {
    auto& state = *impl_;
    std::lock_guard<std::mutex> lock(state.mutex);
    auto current = state.leases.find(lease.lease_token);
    if (current == state.leases.end() || current->second.url != lease.url ||
        current->second.worker != lease.worker_id || current->second.expires <= Clock::now()) return false;
    auto entry = state.entries.find(lease.url);
    if (entry == state.entries.end() || entry->second.token != lease.lease_token ||
        entry->second.status != Impl::Status::Leased) return false;
    state.leases.erase(current);
    entry->second.token.clear();
    if (retryable && entry->second.attempts < state.config.max_attempts &&
        state.pending.size() < state.config.max_pending) {
        entry->second.status = Impl::Status::Pending;
        state.pending.push_back(lease.url);
    } else entry->second.status = Impl::Status::Failed;
    state.changed.notify_all();
    return true;
}

bool CrawlFrontierCoordinator::renew(const CrawlFrontierLease& lease) {
    auto& state = *impl_;
    std::lock_guard<std::mutex> lock(state.mutex);
    auto current = state.leases.find(lease.lease_token);
    if (current == state.leases.end() || current->second.url != lease.url ||
        current->second.worker != lease.worker_id || current->second.expires <= Clock::now()) return false;
    current->second.expires = Clock::now() + state.config.lease_ttl;
    state.changed.notify_all();
    return true;
}

std::chrono::milliseconds CrawlFrontierCoordinator::lease_ttl() const noexcept {
    return impl_->config.lease_ttl;
}

CrawlFrontierSnapshot CrawlFrontierCoordinator::snapshot() const {
    auto& state = *impl_;
    std::lock_guard<std::mutex> lock(state.mutex);
    CrawlFrontierSnapshot result;
    result.pending = state.pending.size();
    result.inflight = state.leases.size();
    result.tracked_urls = state.entries.size();
    for (const auto& item : state.entries) {
        if (item.second.status == Impl::Status::Complete) ++result.completed;
        else if (item.second.status == Impl::Status::Failed) ++result.failed;
    }
    return result;
}

class FrontierExecutor {
public:
    FrontierExecutor(std::size_t count, std::size_t maximum_queued)
        : maximum_queued_(maximum_queued) {
        threads_.reserve(count);
        try {
            for (std::size_t i = 0; i < count; ++i)
                threads_.emplace_back([this] { worker_loop(); });
        } catch (...) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                stopping_ = true;
                ready_.notify_all();
            }
            for (auto& thread : threads_)
                if (thread.joinable()) thread.join();
            throw;
        }
    }
    ~FrontierExecutor() { shutdown(); }
    bool try_submit(std::function<void()> task) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_ || tasks_.size() >= maximum_queued_) return false;
        tasks_.push(std::move(task));
        ready_.notify_one();
        return true;
    }
    void shutdown() noexcept {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) return;
            stopping_ = true;
            ready_.notify_all();
        }
        for (auto& thread : threads_) if (thread.joinable()) thread.join();
    }
private:
    void worker_loop() noexcept {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                ready_.wait(lock, [&] { return stopping_ || !tasks_.empty(); });
                if (stopping_ && tasks_.empty()) return;
                task = std::move(tasks_.front());
                tasks_.pop();
            }
            try { task(); } catch (...) {}
        }
    }
    const std::size_t maximum_queued_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::queue<std::function<void()>> tasks_;
    std::vector<std::thread> threads_;
    bool stopping_ = false;
};

class CrawlFrontierHttpServer::Impl {
public:
    Impl(CrawlFrontierCoordinator& frontier, const CrawlFrontierHttpServerConfig& config)
        : coordinator(frontier), cfg(config), tls(ssl::context::tls_server),
          acceptor(io) {
        if (coordinator.lease_ttl() < std::chrono::seconds(30))
            invalid("remote crawl frontier lease TTL must be at least 30 seconds");
        if (cfg.bind_address.empty() || cfg.server_certificate_chain_file.empty() ||
            cfg.server_private_key_file.empty() || cfg.client_ca_file.empty() ||
            cfg.connection_workers == 0 || cfg.connection_workers > 64 ||
            cfg.maximum_queued_connections == 0 || cfg.maximum_queued_connections > 128 ||
            cfg.socket_timeout_seconds == 0 || cfg.socket_timeout_seconds > 300 ||
            cfg.maximum_requests_per_connection == 0 ||
            cfg.maximum_requests_per_connection > 4096 || cfg.workers.empty() ||
            cfg.workers.size() > 1024)
            invalid("crawl frontier mTLS server configuration is incomplete or outside bounds");
        std::optional<std::string> configured_tenant;
        std::set<std::string> configured_workers;
        for (auto binding : cfg.workers) {
            binding.certificate_sha256 = normalize_fingerprint(binding.certificate_sha256);
            if (!valid_principal(binding.tenant) || !valid_principal(binding.worker_id))
                invalid("crawl frontier worker binding is invalid");
            if (configured_tenant && *configured_tenant != binding.tenant)
                invalid("one crawl frontier coordinator instance is scoped to one tenant");
            configured_tenant = binding.tenant;
            if (!configured_workers.emplace(binding.worker_id).second)
                invalid("duplicate crawl frontier worker identity");
            if (!bindings.emplace(binding.certificate_sha256, std::move(binding)).second)
                invalid("duplicate crawl frontier client certificate fingerprint");
        }
        tls.set_options(ssl::context::default_workarounds |
                        ssl::context::no_sslv2 | ssl::context::no_sslv3);
        if (SSL_CTX_set_min_proto_version(tls.native_handle(), TLS1_3_VERSION) != 1)
            invalid("could not require TLS 1.3 for crawler frontier");
        tls.use_certificate_chain_file(cfg.server_certificate_chain_file);
        tls.use_private_key_file(cfg.server_private_key_file, ssl::context::pem);
        if (SSL_CTX_check_private_key(tls.native_handle()) != 1)
            invalid("crawler frontier server certificate and private key do not match");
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
        // Construct workers only after every operator-supplied bound and TLS
        // credential has been validated. An invalid worker count must never
        // be able to spawn an unbounded thread burst during construction.
        executor = std::make_unique<FrontierExecutor>(
            cfg.connection_workers, cfg.maximum_queued_connections);
    }

    void run() {
        bool expected = false;
        if (!running.compare_exchange_strong(expected, true))
            invalid("crawl frontier accept loop already running");
        boost::system::error_code ec;
        acceptor.non_blocking(true, ec);
        if (ec) { running.store(false); invalid("could not enable non-blocking crawler frontier acceptor"); }
        while (!stopping.load()) {
            tcp::socket socket(io);
            acceptor.accept(socket, ec);
            if (ec) {
                if (stopping.load() || ec == asio::error::operation_aborted ||
                    ec == asio::error::bad_descriptor) break;
                if (ec == asio::error::would_block || ec == asio::error::try_again) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
                if (ec == asio::error::interrupted || ec == asio::error::connection_aborted) continue;
                break;
            }
            auto shared = std::make_shared<tcp::socket>(std::move(socket));
            if (!executor || !executor->try_submit([this, shared] { serve_connection(*shared); })) {
                boost::system::error_code ignored;
                shared->shutdown(tcp::socket::shutdown_both, ignored);
                shared->close(ignored);
            }
        }
        running.store(false);
    }

    void stop() noexcept {
        stopping.store(true);
        boost::system::error_code ignored;
        acceptor.cancel(ignored);
        acceptor.close(ignored);
    }

    void serve_connection(tcp::socket& socket) noexcept {
        try {
            set_socket_timeouts(socket, cfg.socket_timeout_seconds);
            TlsStream stream(std::move(socket), tls);
            boost::system::error_code ec;
            stream.handshake(ssl::stream_base::server, ec);
            if (ec || SSL_get_verify_result(stream.native_handle()) != X509_V_OK) return;
            const auto fingerprint = peer_fingerprint(stream.native_handle());
            const auto binding = bindings.find(fingerprint);
            if (binding == bindings.end()) return;

            beast::flat_buffer buffer;
            for (std::size_t n = 0; n < cfg.maximum_requests_per_connection && !stopping.load(); ++n) {
                http::request_parser<http::string_body> parser;
                parser.header_limit(kHeaderLimit);
                parser.body_limit(kBodyLimit);
                http::read(stream, buffer, parser, ec);
                if (ec == http::error::end_of_stream || ec == beast::error::timeout ||
                    ec == asio::error::operation_aborted) break;
                if (ec) { write_error(stream, 11, http::status::bad_request, "malformed_http_request", false); break; }
                auto request = parser.release();
                const unsigned version = request.version();
                const bool keep_alive = request.keep_alive();
                if (version != 11 || request.method() != http::verb::post) {
                    write_error(stream, version,
                        version != 11 ? http::status::http_version_not_supported : http::status::method_not_allowed,
                        "POST over HTTP/1.1 is required", false);
                    break;
                }
                const auto tenant = request["X-Yukki-Domain"];
                const auto contract = request["X-Crawl-Fabric-Contract"];
                if (std::string(tenant.data(), tenant.size()) != binding->second.tenant) {
                    write_error(stream, version, http::status::forbidden, "invalid_worker", false);
                    break;
                }
                if (std::string(contract.data(), contract.size()) != kContract) {
                    write_error(stream, version, http::status::bad_request, "contract_mismatch", false);
                    break;
                }
                const auto content_type = request[http::field::content_type];
                if (std::string(content_type.data(), content_type.size()) != "application/json") {
                    write_error(stream, version, http::status::unsupported_media_type, "application/json is required", false);
                    break;
                }
                const auto encoding = request[http::field::content_encoding];
                if (!encoding.empty() && encoding != "identity") {
                    write_error(stream, version, http::status::unsupported_media_type, "content encoding is unsupported", false);
                    break;
                }

                http::status status = http::status::ok;
                std::string body;
                try {
                    const auto parsed = json::parse(request.body());
                    if (!parsed.is_object()) invalid("request_body_must_be_object");
                    const auto& object = parsed.as_object();
                    check_contract(object);
                    const std::string target(request.target().data(), request.target().size());

                    if (target == "/v1/crawl-frontier/enqueue-batch") {
                        check_keys(object, {"contract", "urls", "depth"});
                        const auto depth = unsigned_value(required(object, "depth"), "depth");
                        const auto& values = required(object, "urls");
                        if (depth > kMaxDepth || !values.is_array() ||
                            values.as_array().empty() || values.as_array().size() > kMaxBatch)
                            invalid("invalid_url_batch");
                        std::vector<std::string> urls;
                        for (const auto& value : values.as_array())
                            urls.push_back(string_value(value, "url", kMaxUrlBytes));
                        const auto result = coordinator.enqueue_batch(urls, static_cast<std::size_t>(depth));
                        json::object response;
                        response["accepted"] = result.accepted;
                        response["duplicates"] = result.duplicates;
                        body = json::serialize(response);
                    } else if (target == "/v1/crawl-frontier/claim") {
                        check_keys(object, {"contract", "wait_ms"});
                        const auto wait = unsigned_value(required(object, "wait_ms"), "wait_ms");
                        if (wait > 5000) invalid("invalid_wait");
                        const auto result = coordinator.claim(
                            binding->second.worker_id, std::chrono::milliseconds(wait));
                        json::object response;
                        response["lease"] = result.lease ? json::value(serialize_lease(*result.lease))
                                                        : json::value(nullptr);
                        response["done"] = result.done;
                        body = json::serialize(response);
                    } else if (target == "/v1/crawl-frontier/complete" ||
                               target == "/v1/crawl-frontier/fail" ||
                               target == "/v1/crawl-frontier/renew") {
                        if (target == "/v1/crawl-frontier/fail")
                            check_keys(object, {"contract", "lease", "retryable"});
                        else check_keys(object, {"contract", "lease"});
                        auto lease = parse_lease(required(object, "lease"));
                        if (lease.worker_id != binding->second.worker_id) invalid("invalid_worker");
                        bool accepted = false;
                        if (target == "/v1/crawl-frontier/complete") accepted = coordinator.complete(lease);
                        else if (target == "/v1/crawl-frontier/renew") accepted = coordinator.renew(lease);
                        else {
                            const auto& retry = required(object, "retryable");
                            if (!retry.is_bool()) invalid("retryable_must_be_boolean");
                            accepted = coordinator.fail(lease, retry.as_bool());
                        }
                        if (!accepted) { status = http::status::conflict; body = error_body("invalid_lease"); }
                        else body = json::serialize(accepted_response());
                    } else {
                        status = http::status::not_found;
                        body = error_body("unknown_endpoint");
                    }
                } catch (const std::exception& error) {
                    const std::string message(error.what());
                    if (message == "unique_url_limit" || message == "queue_full") {
                        status = http::status::too_many_requests;
                        body = error_body(message);
                    } else if (message == "invalid_worker") {
                        status = http::status::forbidden;
                        body = error_body(message);
                    } else if (message == "invalid_lease") {
                        status = http::status::conflict;
                        body = error_body(message);
                    } else {
                        status = http::status::bad_request;
                        body = error_body(message);
                    }
                }
                auto response = make_response(version, status, std::move(body), keep_alive);
                http::write(stream, response, ec);
                if (ec || !keep_alive) break;
            }
            stream.shutdown(ec);
        } catch (...) {
            // A malformed peer or failed TLS session cannot terminate the listener.
        }
    }

    CrawlFrontierCoordinator& coordinator;
    CrawlFrontierHttpServerConfig cfg;
    asio::io_context io;
    ssl::context tls;
    tcp::acceptor acceptor;
    std::unique_ptr<FrontierExecutor> executor;
    std::map<std::string, CrawlWorkerCertificateBinding> bindings;
    std::atomic<bool> stopping{false}, running{false};
    std::uint16_t bound_port = 0;
};

CrawlFrontierHttpServer::CrawlFrontierHttpServer(
    CrawlFrontierCoordinator& coordinator, const CrawlFrontierHttpServerConfig& config)
    : impl_(std::make_unique<Impl>(coordinator, config)) {}
CrawlFrontierHttpServer::~CrawlFrontierHttpServer() {
    stop();
    if (impl_ && impl_->executor) impl_->executor->shutdown();
}
void CrawlFrontierHttpServer::run() { impl_->run(); }
void CrawlFrontierHttpServer::stop() noexcept { if (impl_) impl_->stop(); }
std::uint16_t CrawlFrontierHttpServer::local_port() const noexcept {
    return impl_ ? impl_->bound_port : 0;
}

} // namespace nvlink::broker::crawl
