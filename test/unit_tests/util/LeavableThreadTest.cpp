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
#include <memory>
#include <thread>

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

/// Closed before the thread has got as far as its first line
TEST(LeavableThread, aThreadWhichWasLeftBeforeItBeganUsesNothingOfTheOwner) {
    struct Owner {
        std::atomic<bool> gone{false};
    };
    auto late = std::make_shared<std::atomic<int>>(0);
    for (int i = 0; i < 1000; ++i) {
        auto owner = std::make_shared<Owner>();
        LeavableThread thread;
        thread.start([owner, late](LeavableThread::Owner&) {
            if (owner->gone) {
                ++*late;
            }
        });
        thread.leave();
        owner->gone = true;
    }
    std::this_thread::sleep_for(500ms);
    EXPECT_EQ(*late, 0) << "of 1000 threads used the owner after leave() had returned";
}
}  // namespace
