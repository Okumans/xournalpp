/*
 * Xournal++
 *
 * The audio system is looked at when somebody asks for it, once. No sound device is involved.
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_AUDIO
#ifdef ENABLE_AUDIO

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>

#include <gtest/gtest.h>

#include "audio/AudioSystem.h"

using xoj::audio::AudioSystem;

TEST(AudioSystemTest, nothingIsDoneUntilSomebodyAsks) {
    std::atomic<int> looks{0};
    {
        AudioSystem system([&]() -> std::shared_ptr<void> {
            ++looks;
            return {};
        });
    }
    EXPECT_EQ(looks, 0);
}

TEST(AudioSystemTest, firstUseLooksOnceOnTheCallersThread) {
    int looks = 0;
    std::thread::id on;
    AudioSystem system([&]() -> std::shared_ptr<void> {
        ++looks;
        on = std::this_thread::get_id();
        return {};
    });
    EXPECT_TRUE(system.wait());
    EXPECT_TRUE(system.wait());
    system.lookInBackground([] { FAIL() << "There is nothing left to look for"; });
    EXPECT_EQ(looks, 1);
    EXPECT_EQ(on, std::this_thread::get_id());
}

TEST(AudioSystemTest, aUseWaitsForTheLookWhichRuns) {
    std::promise<void> release;
    std::atomic<int> looks{0};
    std::atomic<bool> finished{false};
    AudioSystem system([&, ready = release.get_future().share()]() -> std::shared_ptr<void> {
        ++looks;
        ready.wait();
        return {};
    });
    std::thread releaser([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        release.set_value();
    });
#ifdef __linux__
    system.lookInBackground([&] { finished = true; });
    EXPECT_FALSE(finished) << "lookInBackground() waited for the devices";
    EXPECT_TRUE(system.wait());
    EXPECT_TRUE(finished);
#else
    releaser.join();
    system.lookInBackground([&] { finished = true; });
    EXPECT_TRUE(finished);
#endif
    EXPECT_EQ(looks, 1);
    if (releaser.joinable()) {
        releaser.join();
    }
}

TEST(AudioSystemTest, aFailureIsKeptWithItsMessage) {
    AudioSystem system([]() -> std::shared_ptr<void> { throw std::runtime_error("no sound here"); });
    system.lookInBackground([] {});
    EXPECT_FALSE(system.wait());
    EXPECT_EQ(system.getError(), "no sound here");
}

TEST(AudioSystemTest, theEndWaitsForTheLookAndEndsTheSystemOnTheMainThread) {
    std::thread::id endedOn;
    bool ended = false;
    {
        AudioSystem system([&]() -> std::shared_ptr<void> {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            return {nullptr, [&](void*) {
                        ended = true;
                        endedOn = std::this_thread::get_id();
                    }};
        });
        system.lookInBackground([] {});
    }
    EXPECT_TRUE(ended);
    EXPECT_EQ(endedOn, std::this_thread::get_id());
}

#endif
