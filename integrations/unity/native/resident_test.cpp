// SPDX-License-Identifier: MIT
#include "resident.h"

#include <array>
#include <chrono>
#include <limits>
#include <thread>

namespace {
#ifndef OH_UNITY_EXPECT_STUB
bool wait_for(uint64_t session, uint64_t ticket, uint32_t expected) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    do {
        uint32_t done = 0, status = 0;
        const auto result = oh_unity_resident_poll(session, ticket, &done, &status);
        if (result == 0 && done) return status == expected;
        if (result != 0 && result != OH_UNITY_RESIDENT_BUSY) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}
#endif
}

int main() {
    if (oh_unity_resident_abi_version() != 1) return 1;
    uint32_t count = 999;
    const auto available = oh_unity_resident_device_count(&count);
#ifdef OH_UNITY_EXPECT_STUB
    uint64_t handle = 55;
    if (available != 5 || count != 999 ||
        oh_unity_resident_create(0, 3, &handle) != 5 || handle != 55) return 2;
    return 0;
#else
    if (available != 0) return 2;
    if (count == 0) return 77;
    uint64_t wrong_device = 99;
    if (oh_unity_resident_create(std::numeric_limits<int32_t>::max(), 3, &wrong_device) != 5 ||
        wrong_device != 99) return 19;
    std::array<uint64_t, OH_UNITY_RESIDENT_MAX_SESSIONS> sessions{};
    for (auto& session : sessions)
        if (oh_unity_resident_create(0, 3, &session) != 0 || session == 0) return 3;
    const auto session = sessions[0];
    uint64_t rejected = 99;
    if (oh_unity_resident_create(0, 3, &rejected) != OH_UNITY_RESIDENT_LIMIT ||
        rejected != 99) return 4;
    if (oh_unity_resident_create(0, OH_UNITY_MAX_ELEMENTS + 1, &rejected) != 1) return 5;

    double a[] = {1, 2, 3}, b[] = {4, 5, 6}, result[] = {0, 0, 0};
    uint64_t ticket = 0, later = 0;
    if (oh_unity_resident_download(session, 2, result, 3) != 1 ||
        oh_unity_resident_submit_add(session, 0, 1, 2, &ticket) != 1) return 6;
    if (oh_unity_resident_upload(session, 0, a, 3) ||
        oh_unity_resident_upload(session, 1, b, 3)) return 7;
    if (oh_unity_resident_submit_add(session, 0, 1, 0, &ticket) != 1) return 8;
    if (oh_unity_resident_submit_add(session, 0, 1, 2, &ticket) || ticket == 0) return 9;
    if (oh_unity_resident_submit_add(session, 0, 1, 3, &later) != OH_UNITY_RESIDENT_BUSY ||
        oh_unity_resident_download(session, 2, result, 3) != OH_UNITY_RESIDENT_BUSY) return 10;
    if (!wait_for(session, ticket, 0)) return 11;
    if (oh_unity_resident_submit_add(session, 2, 1, 3, &later) ||
        later == ticket || !wait_for(session, later, 0)) return 12;
    uint32_t done = 0, status = 0;
    if (oh_unity_resident_poll(session, ticket, &done, &status) != OH_UNITY_RESIDENT_STALE ||
        oh_unity_resident_download(session, 3, result, 3) ||
        result[0] != 9 || result[1] != 12 || result[2] != 15) return 13;

    const double bad[] = {std::numeric_limits<double>::quiet_NaN(), 2, 3};
    if (oh_unity_resident_upload(session, 0, bad, 3) != 1) return 14;
    const double max[] = {std::numeric_limits<double>::max(), 2, 3};
    if (oh_unity_resident_upload(session, 0, max, 3) ||
        oh_unity_resident_submit_add(session, 0, 0, 2, &ticket) ||
        !wait_for(session, ticket, 4) ||
        oh_unity_resident_download(session, 2, result, 3) != 1) return 15;

    // Close while outstanding must drain and invalidate the old handle.
    if (oh_unity_resident_submit_add(session, 1, 1, 2, &ticket) ||
        oh_unity_resident_close(session) ||
        oh_unity_resident_poll(session, ticket, &done, &status) != OH_UNITY_RESIDENT_STALE) return 16;
    uint64_t replacement = 0;
    if (oh_unity_resident_create(0, 3, &replacement) || replacement == session ||
        oh_unity_resident_close(replacement)) return 17;
    for (std::size_t i = 1; i < sessions.size(); ++i)
        if (oh_unity_resident_close(sessions[i])) return 18;
#ifdef OH_UNITY_FAKE_TEST
    // Concurrent construction must respect the global cap, even while a
    // reserved entry does not yet have its device or worker initialized.
    std::array<uint64_t, 8> concurrent{};
    std::array<uint32_t, 8> results{};
    std::array<std::thread, 8> threads;
    for (std::size_t i = 0; i < threads.size(); ++i)
        threads[i] = std::thread([&, i] {
            results[i] = oh_unity_resident_create(0, 3, &concurrent[i]);
        });
    for (auto& worker : threads) worker.join();
    uint32_t admitted = 0;
    for (std::size_t i = 0; i < results.size(); ++i) {
        if (results[i] == 0) {
            ++admitted;
            if (oh_unity_resident_close(concurrent[i])) return 20;
        } else if (results[i] != OH_UNITY_RESIDENT_LIMIT) return 21;
    }
    if (admitted != OH_UNITY_RESIDENT_MAX_SESSIONS) return 22;
#endif
    return 0;
#endif
}
