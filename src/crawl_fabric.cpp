// SPDX-License-Identifier: MIT
#include "crawl_fabric.h"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <deque>
#include <cctype>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#endif

namespace nvlink::crawler {
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t kMaxDomains = 256;
constexpr std::size_t kMaxUrlBytes = 4096;
constexpr std::size_t kMaxPending = 10000;
constexpr std::size_t kMaxInflight = 128;
constexpr std::size_t kMaxUnique = 10000;
constexpr std::size_t kMaxBytes = 512U * 1024U * 1024U;

std::string lower_ascii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

bool valid_domain_name(const std::string& domain) {
    if (domain.empty() || domain.size() > 253 || domain.front() == '.' ||
        domain.back() == '.') return false;
    std::size_t label_length = 0;
    bool label_starts_hyphen = false;
    char previous = 0;
    for (unsigned char ch : domain) {
        if (ch == '.') {
            if (label_length == 0 || label_length > 63 || previous == '-' || label_starts_hyphen) return false;
            label_starts_hyphen = false;
            label_length = 0;
            previous = '.';
            continue;
        }
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-'))
            return false;
        if (label_length == 0) label_starts_hyphen = ch == '-';
        ++label_length;
        previous = static_cast<char>(ch);
    }
    return label_length > 0 && label_length <= 63 && previous != '-' &&
           !label_starts_hyphen;
}

bool is_ipv4_literal(const std::string& host) {
    if (host.empty()) return false;
    bool dot = false;
    for (char ch : host) {
        if (ch == '.') dot = true;
        else if (ch < '0' || ch > '9') return false;
    }
    return dot;
}

bool domain_allowed(const std::vector<std::string>& allowed, const std::string& host) {
    for (const auto& domain : allowed) {
        if (host == domain) return true;
        if (host.size() > domain.size() &&
            host.compare(host.size() - domain.size(), domain.size(), domain) == 0 &&
            host[host.size() - domain.size() - 1] == '.') return true;
    }
    return false;
}

// The coordinator accepts the canonical URL produced by YuKKi. It deliberately
// rejects credentials, IP literals, fragments and ambiguous authority syntax.
bool extract_host(const std::string& input, std::string* normalized_url,
                  std::string* host) {
    if (input.empty() || input.size() > kMaxUrlBytes ||
        input.find('#') != std::string::npos) return false;
    const auto scheme = input.find("://");
    if (scheme == std::string::npos) return false;
    const std::string protocol = lower_ascii(input.substr(0, scheme));
    if (protocol != "http" && protocol != "https") return false;
    const auto authority_start = scheme + 3;
    const auto authority_end = input.find_first_of("/?", authority_start);
    const auto authority = input.substr(authority_start,
        authority_end == std::string::npos ? std::string::npos : authority_end - authority_start);
    if (authority.empty() || authority.find('@') != std::string::npos ||
        authority.front() == '[') return false;
    const auto colon = authority.find(':');
    std::string parsed_host = lower_ascii(authority.substr(0, colon));
    if (!valid_domain_name(parsed_host) || is_ipv4_literal(parsed_host)) return false;
    if (colon != std::string::npos) {
        const auto port = authority.substr(colon + 1);
        if (port.empty() || port.size() > 5 ||
            !std::all_of(port.begin(), port.end(), [](char c) { return c >= '0' && c <= '9'; }))
            return false;
        unsigned value = 0;
        for (char c : port) value = value * 10U + static_cast<unsigned>(c - '0');
        if (value == 0 || value > 65535) return false;
    }
    *normalized_url = input;
    *host = std::move(parsed_host);
    return true;
}

std::string new_token() {
    // Lease tokens are bearer fencing credentials. Generate them from the
    // operating system CSPRNG rather than a general-purpose PRNG.
    std::array<std::uint8_t, 16> bytes{};
#ifdef _WIN32
    if (BCryptGenRandom(nullptr, bytes.data(),
            static_cast<ULONG>(bytes.size()),
            BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        throw std::runtime_error("could not obtain secure crawl lease randomness");
    }
#else
    const int descriptor = ::open("/dev/urandom", O_RDONLY
#ifdef O_CLOEXEC
        | O_CLOEXEC
#endif
    );
    if (descriptor < 0) throw std::runtime_error("could not open operating-system random source");
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto count = ::read(descriptor, bytes.data() + offset, bytes.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            (void)::close(descriptor);
            throw std::runtime_error("could not read operating-system random source");
        }
        offset += static_cast<std::size_t>(count);
    }
    (void)::close(descriptor);
#endif
    static constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(bytes.size() * 2);
    for (const auto byte : bytes) {
        result.push_back(hex[byte >> 4]);
        result.push_back(hex[byte & 0x0fU]);
    }
    return result;
}
} // namespace

class CrawlFrontier::Impl {
public:
    explicit Impl(const CrawlFrontierConfig& input) : config(input) {
        if (config.allowed_domains.empty() || config.allowed_domains.size() > kMaxDomains ||
            config.max_pending == 0 || config.max_pending > kMaxPending ||
            config.max_inflight == 0 || config.max_inflight > kMaxInflight ||
            config.max_unique_urls == 0 || config.max_unique_urls > kMaxUnique ||
            config.max_depth > 16 || config.max_links_per_page == 0 ||
            config.max_links_per_page > 128 || config.max_attempts == 0 ||
            config.max_attempts > 8 ||
            config.lease_ttl < std::chrono::milliseconds(250) ||
            config.lease_ttl > std::chrono::hours(1) ||
            config.per_domain_delay < std::chrono::milliseconds(100) ||
            config.max_total_bytes == 0 || config.max_total_bytes > kMaxBytes)
            throw std::invalid_argument("crawl frontier configuration is outside supported bounds");

        for (auto& domain : config.allowed_domains) {
            while (!domain.empty() && domain.front() == '.') domain.erase(domain.begin());
            while (!domain.empty() && domain.back() == '.') domain.pop_back();
            domain = lower_ascii(std::move(domain));
            if (!valid_domain_name(domain))
                throw std::invalid_argument("crawl frontier contains an invalid allowlisted domain");
        }
        std::sort(config.allowed_domains.begin(), config.allowed_domains.end());
        config.allowed_domains.erase(
            std::unique(config.allowed_domains.begin(), config.allowed_domains.end()),
            config.allowed_domains.end());
    }

    struct Entry {
        std::string url;
        std::string host;
        std::size_t depth{0};
        std::uint8_t attempts{0};
        enum class Status { Pending, Leased, Complete, Failed } status{Status::Pending};
        std::string token;
    };
    struct LeaseState {
        std::string url;
        std::string worker;
        Clock::time_point expires_at;
    };

    void reap_expired(Clock::time_point now) {
        for (auto it = leases.begin(); it != leases.end();) {
            if (it->second.expires_at > now) { ++it; continue; }
            const std::string token = it->first;
            const std::string url = it->second.url;
            it = leases.erase(it);
            auto entry = entries.find(url);
            if (entry == entries.end() || entry->second.token != token ||
                entry->second.status != Entry::Status::Leased) continue;
            if (entry->second.attempts < config.max_attempts &&
                pending.size() < config.max_pending) {
                entry->second.status = Entry::Status::Pending;
                entry->second.token.clear();
                pending.push_back(url);
            } else {
                entry->second.status = Entry::Status::Failed;
                entry->second.token.clear();
            }
        }
    }

    std::optional<Clock::time_point> next_wakeup() const {
        std::optional<Clock::time_point> next;
        for (const auto& item : leases)
            if (!next || item.second.expires_at < *next) next = item.second.expires_at;
        if (leases.size() >= config.max_inflight) return next;
        for (const auto& url : pending) {
            const auto entry = entries.find(url);
            if (entry == entries.end()) continue;
            const auto it = next_domain.find(entry->second.host);
            const auto when = it == next_domain.end() ? Clock::now() : it->second;
            if (!next || when < *next) next = when;
        }
        return next;
    }

    CrawlFrontierConfig config;
    mutable std::mutex mutex;
    std::condition_variable changed;
    std::unordered_map<std::string, Entry> entries;
    std::deque<std::string> pending;
    std::unordered_map<std::string, LeaseState> leases;
    std::unordered_map<std::string, Clock::time_point> next_domain;
    std::size_t downloaded_bytes{0};
};

CrawlFrontier::CrawlFrontier(const CrawlFrontierConfig& config)
    : impl_(std::make_shared<Impl>(config)) {}

CrawlFrontierResult CrawlFrontier::enqueue(const std::string& value,
                                           std::size_t depth) noexcept {
    std::size_t accepted = 0;
    std::size_t duplicates = 0;
    const auto result = enqueue_batch({value}, depth, &accepted, &duplicates);
    if (result == CrawlFrontierResult::Accepted && accepted == 0)
        return CrawlFrontierResult::Duplicate;
    return result;
}

CrawlFrontierResult CrawlFrontier::enqueue_batch(
    const std::vector<std::string>& values,
    std::size_t depth,
    std::size_t* accepted,
    std::size_t* duplicates) noexcept {
    if (accepted) *accepted = 0;
    if (duplicates) *duplicates = 0;
    try {
        if (depth > impl_->config.max_depth) return CrawlFrontierResult::DepthLimit;
        if (values.empty()) return CrawlFrontierResult::Accepted;

        std::vector<std::pair<std::string, std::string>> normalized;
        normalized.reserve(values.size());
        std::unordered_set<std::string> batch_seen;
        for (const auto& value : values) {
            std::string url, host;
            if (!extract_host(value, &url, &host) ||
                !domain_allowed(impl_->config.allowed_domains, host))
                return CrawlFrontierResult::InvalidUrl;
            if (batch_seen.insert(url).second)
                normalized.emplace_back(std::move(url), std::move(host));
        }

        std::lock_guard<std::mutex> lock(impl_->mutex);
        std::vector<std::pair<std::string, std::string>> pending;
        pending.reserve(normalized.size());
        for (auto& item : normalized) {
            if (impl_->entries.find(item.first) == impl_->entries.end())
                pending.push_back(std::move(item));
        }
        if (impl_->entries.size() + pending.size() > impl_->config.max_unique_urls)
            return CrawlFrontierResult::UniqueUrlLimit;
        if (impl_->pending.size() + pending.size() > impl_->config.max_pending)
            return CrawlFrontierResult::QueueFull;

        for (auto& item : pending) {
            Impl::Entry entry;
            entry.url = item.first;
            entry.host = item.second;
            entry.depth = depth;
            impl_->entries.emplace(entry.url, std::move(entry));
            impl_->pending.push_back(item.first);
        }
        if (accepted) *accepted = pending.size();
        if (duplicates) *duplicates = values.size() - pending.size();
        if (!pending.empty()) impl_->changed.notify_all();
        return CrawlFrontierResult::Accepted;
    } catch (...) {
        return CrawlFrontierResult::InvalidUrl;
    }
}

std::optional<CrawlLease> CrawlFrontier::claim(
    const std::string& worker_id, std::chrono::milliseconds wait_timeout) {
    if (worker_id.empty() || worker_id.size() > 128)
        throw std::invalid_argument("worker identifier must contain 1..=128 bytes");
    auto deadline = Clock::now() + std::max(wait_timeout, std::chrono::milliseconds::zero());
    std::unique_lock<std::mutex> lock(impl_->mutex);
    for (;;) {
        const auto now = Clock::now();
        impl_->reap_expired(now);
        if (impl_->leases.size() < impl_->config.max_inflight) {
            const std::size_t count = impl_->pending.size();
            for (std::size_t index = 0; index < count; ++index) {
                const auto url = std::move(impl_->pending.front());
                impl_->pending.pop_front();
                auto entry = impl_->entries.find(url);
                if (entry == impl_->entries.end() ||
                    entry->second.status != Impl::Entry::Status::Pending) continue;
                const auto gate = impl_->next_domain.find(entry->second.host);
                const auto available_at = gate == impl_->next_domain.end() ? now : gate->second;
                if (available_at > now) {
                    impl_->pending.push_back(url);
                    continue;
                }
                auto& item = entry->second;
                ++item.attempts;
                item.status = Impl::Entry::Status::Leased;
                item.token = new_token();
                const auto expiry = now + impl_->config.lease_ttl;
                impl_->leases.emplace(item.token, Impl::LeaseState{url, worker_id, expiry});
                impl_->next_domain[item.host] = now + impl_->config.per_domain_delay;
                impl_->changed.notify_one();
                return CrawlLease{url, item.depth, worker_id, item.attempts, item.token};
            }
        }
        if (impl_->pending.empty() && impl_->leases.empty()) {
            if (wait_timeout <= std::chrono::milliseconds::zero() || Clock::now() >= deadline)
                return std::nullopt;
            impl_->changed.wait_until(lock, deadline);
            if (Clock::now() >= deadline) return std::nullopt;
            continue;
        }
        if (wait_timeout <= std::chrono::milliseconds::zero() || Clock::now() >= deadline)
            return std::nullopt;
        auto wake_at = impl_->next_wakeup();
        const auto until = wake_at ? std::min(*wake_at, deadline) : deadline;
        if (until <= Clock::now()) {
            impl_->changed.wait_until(lock, deadline);
        } else {
            impl_->changed.wait_until(lock, until);
        }
        if (Clock::now() >= deadline) {
            impl_->reap_expired(Clock::now());
            return std::nullopt;
        }
    }
}

CrawlFrontierResult CrawlFrontier::complete(const CrawlLease& lease) noexcept {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto current = impl_->leases.find(lease.lease_token);
    if (current == impl_->leases.end() || current->second.url != lease.url ||
        current->second.worker != lease.worker_id || current->second.expires_at <= Clock::now())
        return CrawlFrontierResult::InvalidLease;
    auto entry = impl_->entries.find(lease.url);
    if (entry == impl_->entries.end() || entry->second.token != lease.lease_token ||
        entry->second.status != Impl::Entry::Status::Leased)
        return CrawlFrontierResult::InvalidLease;
    impl_->leases.erase(current);
    entry->second.status = Impl::Entry::Status::Complete;
    entry->second.token.clear();
    impl_->changed.notify_all();
    return CrawlFrontierResult::Accepted;
}

CrawlFrontierResult CrawlFrontier::fail(const CrawlLease& lease, bool retryable) noexcept {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto current = impl_->leases.find(lease.lease_token);
    if (current == impl_->leases.end() || current->second.url != lease.url ||
        current->second.worker != lease.worker_id || current->second.expires_at <= Clock::now())
        return CrawlFrontierResult::InvalidLease;
    auto entry = impl_->entries.find(lease.url);
    if (entry == impl_->entries.end() || entry->second.token != lease.lease_token ||
        entry->second.status != Impl::Entry::Status::Leased)
        return CrawlFrontierResult::InvalidLease;
    impl_->leases.erase(current);
    entry->second.token.clear();
    if (retryable && entry->second.attempts < impl_->config.max_attempts &&
        impl_->pending.size() < impl_->config.max_pending) {
        entry->second.status = Impl::Entry::Status::Pending;
        impl_->pending.push_back(lease.url);
    } else {
        entry->second.status = Impl::Entry::Status::Failed;
    }
    impl_->changed.notify_all();
    return CrawlFrontierResult::Accepted;
}

CrawlFrontierResult CrawlFrontier::renew(const CrawlLease& lease) noexcept {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto current = impl_->leases.find(lease.lease_token);
    if (current == impl_->leases.end() || current->second.url != lease.url ||
        current->second.worker != lease.worker_id || current->second.expires_at <= Clock::now())
        return CrawlFrontierResult::InvalidLease;
    current->second.expires_at = Clock::now() + impl_->config.lease_ttl;
    impl_->changed.notify_all();
    return CrawlFrontierResult::Accepted;
}

bool CrawlFrontier::reserve_download_bytes(std::size_t bytes) noexcept {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (bytes > impl_->config.max_total_bytes -
                std::min(impl_->downloaded_bytes, impl_->config.max_total_bytes))
        return false;
    impl_->downloaded_bytes += bytes;
    return true;
}

CrawlFrontierSnapshot CrawlFrontier::snapshot() const noexcept {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    CrawlFrontierSnapshot result;
    result.pending = impl_->pending.size();
    result.inflight = impl_->leases.size();
    result.tracked_urls = impl_->entries.size();
    result.downloaded_bytes = impl_->downloaded_bytes;
    for (const auto& item : impl_->entries) {
        if (item.second.status == Impl::Entry::Status::Complete) ++result.completed;
        else if (item.second.status == Impl::Entry::Status::Failed) ++result.failed;
    }
    return result;
}

std::size_t CrawlFrontier::max_total_bytes() const noexcept { return impl_->config.max_total_bytes; }
std::size_t CrawlFrontier::max_depth() const noexcept { return impl_->config.max_depth; }
std::size_t CrawlFrontier::max_links_per_page() const noexcept { return impl_->config.max_links_per_page; }
std::chrono::milliseconds CrawlFrontier::lease_renew_interval() const noexcept {
    return std::max(std::chrono::milliseconds(25), impl_->config.lease_ttl / 3);
}
std::chrono::milliseconds CrawlFrontier::lease_renew_interval() const noexcept {
    return std::max(std::chrono::milliseconds(25), impl_->config.lease_ttl / 3);
}

bool CrawlFrontier::allows_domains(const std::vector<std::string>& input) const noexcept {
    std::vector<std::string> domains;
    domains.reserve(input.size());
    for (auto domain : input) {
        while (!domain.empty() && domain.front() == '.') domain.erase(domain.begin());
        while (!domain.empty() && domain.back() == '.') domain.pop_back();
        domains.push_back(lower_ascii(std::move(domain)));
    }
    std::sort(domains.begin(), domains.end());
    domains.erase(std::unique(domains.begin(), domains.end()), domains.end());
    return domains == impl_->config.allowed_domains;
}

} // namespace nvlink::crawler
