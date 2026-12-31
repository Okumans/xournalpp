/*
 * Xournal++
 *
 * The programs of plugins do not outlive an application which crashes or is killed. The test program starts itself for
 * it: the second one starts a program and dies.
 *
 * @license GNU GPLv2 or later
 */

#include <cstdlib>  // for _Exit
#include <memory>   // for unique_ptr
#include <string>   // for string

#include <gtest/gtest.h>

#ifndef _WIN32
#include <csignal>  // for raise

#include <unistd.h>  // for getpid
#endif

#include "control/CrashHandler.h"
#include "plugin/process/BackgroundProcess.h"

#include "Talker.h"

namespace {

using xoj::test::isAlive;
using xoj::test::readPid;

constexpr const char* FOLDER_VARIABLE = "XOJ_TEST_CRASH_FOLDER";

class ProcessCrashTest: public ::testing::Test {
protected:
    void SetUp() override {
        GTEST_FLAG_SET(death_test_style, "threadsafe");  // The test program is started anew
        // The second program runs this again: it has the folder of the first one
        if (const char* given = g_getenv(FOLDER_VARIABLE)) {
            folder = given;
        } else {
            char* made = g_dir_make_tmp("xoj-crash-XXXXXX", nullptr);
            folder = made;
            g_free(made);
            g_setenv(FOLDER_VARIABLE, folder.string().c_str(), true);
            owner = true;
        }
    }
    void TearDown() override {
        for (const char* file: {"program", "child"}) {
            xoj::test::endProgram(readPid(folder / file));
        }
        if (owner) {
            std::error_code ec;
            fs::remove_all(folder, ec);
            g_unsetenv(FOLDER_VARIABLE);
        }
    }

    /// Starts a program which has a child, and returns it when both run
    std::unique_ptr<BackgroundProcess> startWithChild() {
        BackgroundProcess::Request request;
        request.argv = {xoj::test::talkerPath(), "pid", "program", "spawn", "child", "60000", "wait"};
        request.folder = folder;
        std::string error;
        auto running = BackgroundProcess::start(request, [](BackgroundProcess::Result) {}, error);
        for (int i = 0; i < 1000 && !(readPid(folder / "program") && readPid(folder / "child")); ++i) {
            g_usleep(10000);
        }
        if (!readPid(folder / "child")) {
            std::_Exit(100);  // Not the way the test expects the end
        }
        return running;
    }

    bool ends(const char* file) const {
        const long pid = readPid(folder / file);
        for (int i = 0; i < 500 && isAlive(pid); ++i) {
            g_usleep(10000);
        }
        return pid > 0 && !isAlive(pid);
    }

    fs::path folder;
    bool owner = false;
};

#ifdef _WIN32

TEST_F(ProcessCrashTest, windowsEndsTheProgramsOfAnApplicationWhichIsGone) {
    EXPECT_EXIT(
            {
                auto running = startWithChild();
                std::_Exit(7);  // No destructor runs
            },
            ::testing::ExitedWithCode(7), "");
    EXPECT_TRUE(ends("program"));
    EXPECT_TRUE(ends("child"));
}

#else

TEST_F(ProcessCrashTest, theCrashHandlerEndsTheProgramsAndAllTheyStarted) {
    // The handler sends the signal on to the whole process and exits then. Another thread may take the signal first
    const auto crashed = [](int status) {
        return ::testing::ExitedWithCode(1)(status) || ::testing::KilledBySignal(SIGSEGV)(status);
    };
    EXPECT_EXIT(
            {
                installCrashHandlers();
                auto running = startWithChild();
                std::raise(SIGSEGV);
            },
            crashed, "Crash Handler");
    EXPECT_TRUE(ends("program"));
    EXPECT_TRUE(ends("child"));
}

#ifdef __linux__
TEST_F(ProcessCrashTest, linuxEndsTheProgramOfAnApplicationWhichIsKilled) {
    EXPECT_EXIT(
            {
                auto running = startWithChild();
                kill(getpid(), SIGKILL);
            },
            ::testing::KilledBySignal(SIGKILL), "");
    EXPECT_TRUE(ends("program"));
    // What the program started is not reached then: TearDown() ends it
}
#endif

#endif

}  // namespace
