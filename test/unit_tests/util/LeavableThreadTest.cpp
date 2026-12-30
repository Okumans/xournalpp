/*
 * Xournal++
 *
 * Tests for LeavableThread: what is waited for when the owner leaves
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <chrono>
#include <future>

#include <gtest/gtest.h>

#include "util/LeavableThread.h"

namespace {
using namespace std::chrono_literals;
using xoj::util::LeavableThread;

TEST(LeavableThread, leavingDoesNotWaitForWorkWithoutTheOwner) {
    std::promise<void> reached;
    std::promise<void> release;
    std::promise<bool> stays;
    {
        LeavableThread thread;
        thread.start([&](LeavableThread::Owner& owner) {
            stays.set_value(owner.workWithout([&] {
                reached.set_value();
                release.get_future().wait_for(10s);
            }));
        });
        EXPECT_TRUE(thread.isRunning());
        reached.get_future().wait();
        const auto start = std::chrono::steady_clock::now();
        thread.leave();
        EXPECT_LT(std::chrono::steady_clock::now() - start, 5s);
        EXPECT_FALSE(thread.isRunning());
    }
    release.set_value();
    EXPECT_FALSE(stays.get_future().get());
}

TEST(LeavableThread, leavingWaitsForTheOtherWork) {
    std::promise<void> reached;
    std::atomic<bool> done{false};
    LeavableThread thread;
    thread.start([&](LeavableThread::Owner& owner) {
        EXPECT_TRUE(owner.workWithout([] {}));
        reached.set_value();
        std::this_thread::sleep_for(100ms);
        done = true;
    });
    reached.get_future().wait();
    thread.leave();
    EXPECT_TRUE(done);
}
}  // namespace
