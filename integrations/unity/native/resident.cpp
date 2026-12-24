// SPDX-License-Identifier: MIT
#include "resident.h"
#include "resident_device.h"

#include <array>
#include <cmath>
#include <condition_variable>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace {
namespace mf = nvlink::math_fabric;
constexpr uint32_t code(mf::Status status) noexcept { return static_cast<uint32_t>(status); }
constexpr uint32_t invalid = code(mf::Status::invalid_argument);
constexpr uint32_t unavailable = code(mf::Status::backend_unavailable);
constexpr uint32_t ok = code(mf::Status::ok);
constexpr uint32_t busy = OH_UNITY_RESIDENT_BUSY;
constexpr uint32_t stale = OH_UNITY_RESIDENT_STALE;
constexpr uint32_t limit = OH_UNITY_RESIDENT_LIMIT;

struct Work {
    uint32_t lhs, rhs, out;
};

enum class Phase { idle, queued, running, terminal };

class Session {
public:
    Session(std::unique_ptr<oh_unity::ResidentDevice> device, uint32_t count)
        : device_(std::move(device)), count_(count), worker_([this] { run(); }) {}
    ~Session() { shutdown(); }

    uint32_t upload(uint32_t slot, const double* data, uint32_t count) {
        if (slot >= ready_.size() || !data || count != count_) return invalid;
        std::lock_guard<std::mutex> guard(mutex_);
        if (closing_) return stale;
        if (phase_ != Phase::idle) return busy;
        for (uint32_t i = 0; i < count; ++i) {
            if (!std::isfinite(data[i])) return invalid;
        }
        ready_[slot] = false;
        const auto result = device_->upload(slot, data, count);
        ready_[slot] = result == mf::Status::ok;
        return code(result);
    }

    uint32_t download(uint32_t slot, double* data, uint32_t count) {
        if (slot >= ready_.size() || !data || count != count_) return invalid;
        std::lock_guard<std::mutex> guard(mutex_);
        if (closing_) return stale;
        if (phase_ != Phase::idle) return busy;
        if (!ready_[slot]) return invalid;
        return code(device_->download(slot, data, count));
    }

    uint32_t submit(Work work, uint64_t* ticket) {
        if (!ticket || work.lhs >= ready_.size() || work.rhs >= ready_.size() ||
            work.out >= ready_.size() || work.out == work.lhs || work.out == work.rhs)
            return invalid;
        std::lock_guard<std::mutex> guard(mutex_);
        if (closing_) return stale;
        if (phase_ != Phase::idle) return busy;
        if (!ready_[work.lhs] || !ready_[work.rhs]) return invalid;
        if (next_ticket_ == std::numeric_limits<uint64_t>::max()) return limit;
        current_ticket_ = next_ticket_++;
        work_ = work;
        ready_[work.out] = false;
        phase_ = Phase::queued;
        *ticket = current_ticket_;
        cv_.notify_one();
        return ok;
    }

    uint32_t poll(uint64_t ticket, uint32_t* complete, uint32_t* status) {
        if (!complete || !status || complete == status || ticket == 0) return invalid;
        std::unique_lock<std::mutex> guard(mutex_, std::try_to_lock);
        if (!guard.owns_lock()) return busy;
        if (closing_ || current_ticket_ != ticket || phase_ == Phase::idle) return stale;
        if (phase_ != Phase::terminal) {
            *complete = 0;
            *status = busy;
            return ok;
        }
        *status = code(result_);
        *complete = 1;
        phase_ = Phase::idle;
        current_ticket_ = 0;
        return ok;
    }

    // Registry designates one owner for close. No worker touches memory after join.
    void shutdown() {
        {
            std::lock_guard<std::mutex> guard(mutex_);
            closing_ = true;
        }
        cv_.notify_one();
        if (worker_.joinable()) worker_.join();
        std::lock_guard<std::mutex> guard(mutex_);
        device_.reset();
    }

private:
    void run() {
        std::unique_lock<std::mutex> guard(mutex_);
        for (;;) {
            cv_.wait(guard, [this] { return closing_ || phase_ == Phase::queued; });
            if (phase_ != Phase::queued) return;
            const Work work = work_;
            phase_ = Phase::running;
            guard.unlock();
            const auto result = device_->add(work.lhs, work.rhs, work.out);
            guard.lock();
            result_ = result;
            ready_[work.out] = result == mf::Status::ok;
            phase_ = Phase::terminal;
            if (closing_) return;
        }
    }

    std::unique_ptr<oh_unity::ResidentDevice> device_;
    const uint32_t count_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::array<bool, OH_UNITY_RESIDENT_SLOTS> ready_{};
    Phase phase_{Phase::idle};
    bool closing_{false};
    uint64_t next_ticket_{1};
    uint64_t current_ticket_{0};
    Work work_{};
    mf::Status result_{mf::Status::backend_unavailable};
    std::thread worker_; // declared last: all worker-visible members initialized
};

struct Entry {
    uint64_t token{0};
    bool transition{false}; // constructing or closing; capacity remains reserved
    std::shared_ptr<Session> session;
};
struct Registry {
    std::mutex mutex;
    std::array<Entry, OH_UNITY_RESIDENT_MAX_SESSIONS> entries{};
    uint64_t next{1};
};
Registry registry;

std::shared_ptr<Session> lookup(uint64_t token) {
    std::lock_guard<std::mutex> guard(registry.mutex);
    for (auto& entry : registry.entries)
        if (token != 0 && entry.token == token && !entry.transition) return entry.session;
    return {};
}

template<class Action>
uint32_t with_session(uint64_t token, Action action) noexcept {
    try {
        auto session = lookup(token);
        return session ? action(*session) : stale;
    } catch (...) { return unavailable; }
}

void clear_entry(std::size_t index) {
    std::lock_guard<std::mutex> guard(registry.mutex);
    registry.entries[index] = {};
}
} // namespace

extern "C" uint32_t oh_unity_resident_abi_version(void) noexcept { return 1; }

extern "C" uint32_t oh_unity_resident_device_count(uint32_t* count) noexcept {
    if (!count) return invalid;
    uint32_t actual = 0;
    const auto status = oh_unity::device_count(actual);
    if (status == mf::Status::ok) *count = actual;
    return code(status);
}

extern "C" uint32_t oh_unity_resident_create(int32_t ordinal, uint32_t count,
    uint64_t* token) noexcept {
    if (!token || ordinal < 0 || count == 0 || count > OH_UNITY_MAX_ELEMENTS) return invalid;
    std::size_t index = registry.entries.size();
    uint64_t id = 0;
    try {
        {
            std::lock_guard<std::mutex> guard(registry.mutex);
            for (std::size_t i = 0; i < registry.entries.size(); ++i) {
                if (registry.entries[i].token == 0) { index = i; break; }
            }
            if (index == registry.entries.size() ||
                registry.next == std::numeric_limits<uint64_t>::max()) return limit;
            id = registry.next++;
            registry.entries[index].token = id;
            registry.entries[index].transition = true;
        }
        mf::Status status = mf::Status::backend_unavailable;
        auto device = oh_unity::create_device(ordinal, count, status);
        if (!device || status != mf::Status::ok) {
            device.reset();
            clear_entry(index);
            return status == mf::Status::ok ? unavailable : code(status);
        }
        auto session = std::make_shared<Session>(std::move(device), count);
        {
            std::lock_guard<std::mutex> guard(registry.mutex);
            registry.entries[index].session = std::move(session);
            registry.entries[index].transition = false;
        }
        *token = id;
        return ok;
    } catch (...) {
        if (id != 0) clear_entry(index);
        return unavailable;
    }
}

extern "C" uint32_t oh_unity_resident_upload(uint64_t session, uint32_t slot,
    const double* values, uint32_t count) noexcept {
    return with_session(session, [&](Session& s) { return s.upload(slot, values, count); });
}
extern "C" uint32_t oh_unity_resident_download(uint64_t session, uint32_t slot,
    double* values, uint32_t count) noexcept {
    return with_session(session, [&](Session& s) { return s.download(slot, values, count); });
}
extern "C" uint32_t oh_unity_resident_submit_add(uint64_t session, uint32_t lhs,
    uint32_t rhs, uint32_t output, uint64_t* ticket) noexcept {
    return with_session(session, [&](Session& s) { return s.submit({lhs, rhs, output}, ticket); });
}
extern "C" uint32_t oh_unity_resident_poll(uint64_t session, uint64_t ticket,
    uint32_t* complete, uint32_t* operation_status) noexcept {
    return with_session(session, [&](Session& s) { return s.poll(ticket, complete, operation_status); });
}
extern "C" uint32_t oh_unity_resident_close(uint64_t token) noexcept {
    try {
        std::size_t index = registry.entries.size();
        std::shared_ptr<Session> session;
        {
            std::lock_guard<std::mutex> guard(registry.mutex);
            for (std::size_t i = 0; i < registry.entries.size(); ++i) {
                auto& entry = registry.entries[i];
                if (token != 0 && entry.token == token && !entry.transition) {
                    index = i;
                    entry.transition = true;
                    session = entry.session;
                    break;
                }
            }
        }
        if (!session) return stale;
        session->shutdown(); // drains even when no caller consumed the ticket
        clear_entry(index);
        return ok;
    } catch (...) { return unavailable; }
}
