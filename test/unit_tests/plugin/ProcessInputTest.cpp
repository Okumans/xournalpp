/*
 * Xournal++
 *
 * Writing to a program which runs. Without a window, so that it also runs on Windows, whose pipes have code of their
 * own
 *
 * @license GNU GPLv2 or later
 */

#include <csignal>
#include <memory>
#include <optional>
#include <string>

#include <gtest/gtest.h>

#include "plugin/process/BackgroundProcess.h"

#include "Talker.h"
#include "WaitFor.h"
#include "config-features.h"

#ifdef ENABLE_PLUGINS

namespace {

using Written = BackgroundProcess::Written;
using xoj::test::runMainLoop;
using xoj::test::waitFor;

struct Program {
    std::optional<BackgroundProcess::Result> result;
    std::unique_ptr<BackgroundProcess> process;

    explicit Program(std::vector<std::string> arguments) {
        BackgroundProcess::Request request;
        request.argv = {xoj::test::talkerPath()};
        request.argv.insert(request.argv.end(), arguments.begin(), arguments.end());
        request.keepInput = true;
        request.folder = fs::temp_directory_path();
        std::string error;
        process = BackgroundProcess::start(
                request, [this](BackgroundProcess::Result r) { result = std::move(r); }, error);
        EXPECT_TRUE(process) << error;
    }
    std::string output() {
        EXPECT_TRUE(waitFor([&] { return result.has_value(); }, 30));
        return result && result->out ? *result->out : "(none)";
    }
};

TEST(ProcessInputTest, whatIsWrittenLaterDoesNotOvertakeWhatWaits) {
    Program p({"echo"});
    EXPECT_EQ(p.process->write(std::string(120000, 'x')), Written::TAKEN);  // A part waits
    g_usleep(300000);  // The program reads the other without the main loop, so the pipe has room again
    EXPECT_EQ(p.process->write("END"), Written::TAKEN);
    p.process->closeInput();
    EXPECT_EQ(p.process->write("late"), Written::CLOSED) << "although much still waits";
    EXPECT_EQ(p.output(), std::string(120000, 'x') + "END");
}

TEST(ProcessInputTest, whatWasReadMakesRoom) {
    Program p({"count"});
    const std::string part(8 * 1024 * 1024, 'x');
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(p.process->write(part), Written::TAKEN) << i;
        runMainLoop(200);
    }
    p.process->closeInput();
    EXPECT_EQ(p.output(), std::to_string(8 * part.size()));
}

TEST(ProcessInputTest, aProgramWhichDoesNotReadHoldsNothingUp) {
    Program p({"sleep", "60000"});
    const gint64 start = g_get_monotonic_time();
    EXPECT_EQ(p.process->write(std::string(BackgroundProcess::MAX_WAITING, 'x')), Written::TAKEN);
    Written last = Written::TAKEN;
    for (int i = 0; i < 33 && last == Written::TAKEN; ++i) {
        last = p.process->write(std::string(1024 * 1024, 'x'));
    }
    EXPECT_EQ(last, Written::FULL);
    runMainLoop(100);
    EXPECT_LT(g_get_monotonic_time() - start, 10 * G_USEC_PER_SEC);
    p.process->stop();
    EXPECT_EQ(p.process->write("y"), Written::CLOSED);
    EXPECT_TRUE(waitFor([&] { return p.result.has_value(); }, 10));
}

TEST(ProcessInputTest, stopClosesTheInputAlsoWhileDataWait) {
    Program p({"ignore-term", "sleep", "300", "count"});
    EXPECT_EQ(p.process->write(std::string(1000000, 'x')), Written::TAKEN);
    runMainLoop(50);
    p.process->stop();
    ASSERT_TRUE(waitFor([&] { return p.result.has_value(); }, 10));
    EXPECT_EQ(p.result->code, 0) << "it was killed: it did not see the end";
}

TEST(ProcessInputTest, aProgramWhichClosesItsInputEndsNothing) {
#ifndef G_OS_WIN32
    auto* before = std::signal(SIGPIPE, SIG_DFL);
#endif
    {
        Program p({"close-input", "sleep", "60000"});
        EXPECT_TRUE(waitFor([&] { return p.process->write("x") == Written::CLOSED; }, 10));
    }
#ifndef G_OS_WIN32
    std::signal(SIGPIPE, before);
#endif
}

TEST(ProcessInputTest, variablesAreSetAndTakenAway) {
    g_setenv("XOJ_TEST_TAKEN", "there", true);
    BackgroundProcess::Request request;
    request.argv = {xoj::test::talkerPath(), "env", "XOJ_TEST_TAKEN", "env", "XOJ_TEST_NEW"};
    request.env = {{"XOJ_TEST_TAKEN", std::nullopt}, {"XOJ_TEST_NEW", "a b=c"}};
    request.folder = fs::temp_directory_path();
    std::optional<BackgroundProcess::Result> result;
    std::string error;
    const auto process =
            BackgroundProcess::start(request, [&](BackgroundProcess::Result r) { result = std::move(r); }, error);
    ASSERT_TRUE(process) << error;
    ASSERT_TRUE(waitFor([&] { return result.has_value(); }, 30));
    std::string out = *result->out;
    std::erase(out, '\r');
    EXPECT_EQ(out, "(unset)\na b=c\n");
    g_unsetenv("XOJ_TEST_TAKEN");
}

TEST(ProcessInputTest, theProgramIsLookedForInThePathOfTheApplication) {
    const std::string before = g_getenv("PATH");
    const std::string folder = fs::path(xoj::test::talkerPath()).parent_path().string();
    g_setenv("PATH", (folder + G_SEARCHPATH_SEPARATOR_S + before).c_str(), true);
    BackgroundProcess::Request request;
    request.argv = {"talker", "print", "found"};
    request.env = {{"PATH", before}};  // It is not there. On Windows the program finds its libraries by this PATH
    request.folder = fs::temp_directory_path();
    std::optional<BackgroundProcess::Result> result;
    std::string error;
    const auto process =
            BackgroundProcess::start(request, [&](BackgroundProcess::Result r) { result = std::move(r); }, error);
    g_setenv("PATH", before.c_str(), true);
    ASSERT_TRUE(process) << error;
    ASSERT_TRUE(waitFor([&] { return result.has_value(); }, 30));
    EXPECT_EQ(result->out, "found");
}

}  // namespace

#endif
