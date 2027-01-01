/*
 * Xournal++
 *
 * Tests of the export options of the command line. They end before the application is started, so they can run
 * without a display.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <config-test.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <gtest/gtest.h>

#include "control/XournalMain.h"

#include "filesystem.h"

// On Windows, g_application_run() takes the command line of the process instead of the arguments it is given
#ifndef _WIN32

namespace {

class CommandLineExportTest: public ::testing::Test {
protected:
    void SetUp() override {
        char* made = g_dir_make_tmp("xoj-cli-XXXXXX", nullptr);
        ASSERT_TRUE(made);
        dir = fs::path(made);
        g_free(made);
        input = dir / "notes.xopp";
        fs::copy_file(fs::path(GET_TESTFILE(u8"load/strokes.xopp")), input);
        original = bytes(input);
    }

    void TearDown() override { fs::remove_all(dir); }

    static std::string bytes(const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    /// Runs the application's main function, returns its exit code and keeps what it wrote to stderr
    int run(std::vector<std::string> args) {
        args.insert(args.begin(), "xournalpp");
        std::vector<char*> argv;
        for (auto& a: args) {
            argv.push_back(a.data());
        }
        argv.push_back(nullptr);
        ::testing::internal::CaptureStderr();
        const int result = XournalMain::run(static_cast<int>(args.size()), argv.data());
        errors = ::testing::internal::GetCapturedStderr();
        return result;
    }

    std::string in(const char* name) const { return (dir / name).string(); }

    fs::path dir;
    fs::path input;
    std::string original;
    std::string errors;
};

TEST_F(CommandLineExportTest, theInputFileIsNeverTheOutput) {
    // The same file under other names too
    std::vector<std::vector<std::string>> calls = {
            {"-p", input.string(), input.string()},
            {"-p", (dir / "." / "notes.xopp").string(), input.string()},
            {"-s", input.string(), input.string()},
    };
    std::error_code noHardLinks;  // Not every file system has them
    fs::create_hard_link(input, dir / "same.png", noHardLinks);
    if (!noHardLinks) {
        calls.push_back({"-i", in("same.png"), input.string()});
    }
    for (const auto& call: calls) {
        EXPECT_NE(run(call), 0) << call[0] << " " << call[1];
        EXPECT_NE(errors.find("input file"), std::string::npos) << errors;
        EXPECT_EQ(bytes(input), original) << call[0] << " " << call[1];
    }
}

TEST_F(CommandLineExportTest, anUnknownImageExtensionIsRefused) {
    for (const char* name: {"out.jpg", "out.pdf", "out"}) {
        EXPECT_NE(run({"-i", in(name), input.string()}), 0) << name;
        EXPECT_NE(errors.find(".png"), std::string::npos) << errors;
        EXPECT_FALSE(fs::exists(dir / name)) << name;
    }
}

TEST_F(CommandLineExportTest, knownImageExtensionsAreWrittenInTheirFormat) {
    EXPECT_EQ(run({"-i", in("a.png"), input.string()}), 0) << errors;
    EXPECT_EQ(run({"-i", in("b.svg"), input.string()}), 0) << errors;
    EXPECT_EQ(run({"-i", in("c.PNG"), input.string()}), 0) << errors;
    EXPECT_EQ(run({"-i", in("e.SVG"), input.string()}), 0) << errors;
    EXPECT_EQ(run({"-p", in("d.pdf"), input.string()}), 0) << errors;
    EXPECT_EQ(bytes(dir / "a.png").substr(1, 3), "PNG");
    EXPECT_NE(bytes(dir / "b.svg").find("<svg"), std::string::npos);
    EXPECT_EQ(bytes(dir / "c.PNG").substr(1, 3), "PNG");
    EXPECT_NE(bytes(dir / "e.SVG").find("<svg"), std::string::npos);
    EXPECT_EQ(bytes(dir / "d.pdf").substr(0, 4), "%PDF");
}

TEST_F(CommandLineExportTest, anExportWithoutInputFileIsAnError) {
    for (const char* option: {"-p", "-i", "-s"}) {
        EXPECT_NE(run({option, in("out.png")}), 0) << option;
        EXPECT_NE(errors.find("input file"), std::string::npos) << errors;
        EXPECT_FALSE(fs::exists(dir / "out.png")) << option;
    }
}

TEST_F(CommandLineExportTest, furtherInputFilesAreNamed) {
    EXPECT_EQ(run({"-p", in("out.pdf"), input.string(), in("second.xopp")}), 0) << errors;
    EXPECT_NE(errors.find("second.xopp"), std::string::npos) << errors;
    EXPECT_TRUE(fs::exists(dir / "out.pdf"));
}

}  // namespace

#endif
