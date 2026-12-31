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
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/XojPage.h"
#include "plugin/process/BackgroundProcess.h"
#include "plugin/process/ProcessTree.h"

#include "DeathTestLocale.h"
#include "DocumentEdit.h"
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
    xoj::test::DeathTestLocale locale;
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

TEST_F(ProcessCrashTest, everySignalWhichAsksToEndTheApplicationEndsThePrograms) {
    for (const int sig: {SIGTERM, SIGINT, SIGHUP, SIGQUIT}) {
        SCOPED_TRACE(sig);
        std::error_code ec;
        fs::remove(folder / "program", ec);
        fs::remove(folder / "child", ec);
        EXPECT_EXIT(
                {
                    std::signal(sig, SIG_DFL);  // A job in the background of a shell gets QUIT ignored
                    installCrashHandlers();
                    auto running = startWithChild();
                    std::raise(sig);
                },
                ::testing::ExitedWithCode(1), "Force close");
        EXPECT_TRUE(ends("program"));
        EXPECT_TRUE(ends("child"));
        for (const char* file: {"program", "child"}) {
            xoj::test::endProgram(readPid(folder / file));
        }
    }
}

TEST_F(ProcessCrashTest, aBusErrorIsACrashWithItsEmergencySave) {
    const auto crashed = [](int status) {
        return ::testing::ExitedWithCode(1)(status) || ::testing::KilledBySignal(SIGBUS)(status);
    };
    EXPECT_EXIT(
            {
                DocumentHandler handler;
                Document document(&handler);
                document.addPage(xoj::test::writeTo(document), std::make_shared<XojPage>(100, 100));
                installCrashHandlers();
                setEmergencyDocument(&document);
                auto running = startWithChild();
                std::raise(SIGBUS);
            },
            crashed, "Successfully saved document");
    EXPECT_TRUE(ends("program"));
    EXPECT_TRUE(ends("child"));
}

TEST_F(ProcessCrashTest, aHangupWhichIsIgnoredStaysIgnored) {
    // As under nohup
    EXPECT_EXIT(
            {
                std::signal(SIGHUP, SIG_IGN);
                installCrashHandlers();
                std::raise(SIGHUP);
                std::_Exit(3);
            },
            ::testing::ExitedWithCode(3), "");
}

/// The crash handler ends what is in its list: a number stays there only as long as the group is surely the program's
TEST_F(ProcessCrashTest, theNumberOfAProgramWhichHasEndedIsForgotten) {
    const auto run = [this](std::vector<std::string> arguments, const auto& meanwhile) {
        BackgroundProcess::Request request;
        request.argv = {xoj::test::talkerPath()};
        request.argv.insert(request.argv.end(), arguments.begin(), arguments.end());
        request.folder = folder;
        std::string error;
        bool done = false;
        auto running = BackgroundProcess::start(request, [&done](BackgroundProcess::Result) { done = true; }, error);
        ASSERT_TRUE(running) << error;
        EXPECT_EQ(ProcessTree::listed(), 1);
        meanwhile(done);
    };

    // What it leaves behind has left its group and keeps the output open: the group is empty, and its number free
    run({"child", "child", "daemon", "sleep", "60000", ";", "exit", "0"}, [](const bool& done) {
        for (int i = 0; i < 80 && ProcessTree::listed() > 0 && !done; ++i) {
            g_main_context_iteration(nullptr, false);
            g_usleep(5000);
        }
        EXPECT_EQ(ProcessTree::listed(), 0);
        EXPECT_FALSE(done) << "what holds the output is waited for a second";
    });
    xoj::test::endProgram(readPid(folder / "child"));

    // What it leaves in its group is left alone once it is over
    std::error_code ec;
    fs::remove(folder / "child", ec);
    run({"child", "child", "quiet", "sleep", "60000", ";"}, [](const bool& done) {
        for (int i = 0; i < 1000 && !done; ++i) {
            g_main_context_iteration(nullptr, false);
            g_usleep(5000);
        }
        EXPECT_TRUE(done);
        EXPECT_EQ(ProcessTree::listed(), 0);
    });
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
