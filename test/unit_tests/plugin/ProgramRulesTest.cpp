/*
 * Xournal++
 *
 * programs= of plugin.ini: what a plugin may then start, and when the user is asked again. Without a window, so that it
 * also runs on Windows
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <string>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "plugin/PluginPermissions.h"
#include "plugin/process/ProgramRules.h"

#include "TempDir.h"
#include "config-features.h"

#ifdef ENABLE_PLUGINS

namespace {

using xoj::plugin::Permission;
using xoj::plugin::PermissionSet;
using Names = std::vector<std::string>;

PermissionSet with(const char* programs, const char* permissions = "processes") {
    return PermissionSet::parse(permissions, programs);
}

/// What was allowed, as the settings keep it
PermissionSet kept(const PermissionSet& set) {
    return PermissionSet::fromStored(set.serialize(), set.serializePrograms());
}

TEST(ProgramRulesTest, namesAreOnlyNames) {
    for (const char* name: {"claude", "pdftoppm", "python3.11", "g++", "x_y-z.cmd"}) {
        EXPECT_TRUE(isProgramName(name)) << name;
    }
    for (const char* name: {"", "/bin/sh", "./helper", "..\\x", "C:x", "sh -c", "a;b", ".hidden", "-v", "claud\xc3\xa9",
                            "a\xe2\x80\xae"
                            "b"}) {
        EXPECT_FALSE(isProgramName(name)) << name;
    }
    const PermissionSet set = with(" claude , /bin/sh,, claude ,sh -c");
    ASSERT_TRUE(set.limitsPrograms());
    EXPECT_EQ(set.getPrograms(), Names{"claude"});
    EXPECT_NE(set.describeUnknownWarning().find("/bin/sh, sh -c"), std::string::npos) << set.describeUnknownWarning();
}

TEST(ProgramRulesTest, aLineWhichNamesNothingAllowsNothing) {
    for (const char* programs: {"", "  ", "/bin/sh"}) {
        const PermissionSet set = with(programs);
        ASSERT_TRUE(set.limitsPrograms()) << programs;
        EXPECT_TRUE(set.getPrograms().empty()) << programs;
        EXPECT_TRUE(kept(set).limitsPrograms()) << programs;
    }
    EXPECT_FALSE(with(nullptr).limitsPrograms());
}

TEST(ProgramRulesTest, moreProgramsAreAskedAboutAndFewerAreNot) {
    const PermissionSet one = kept(with("claude"));
    EXPECT_TRUE(with("claude").isSubsetOf(one));
    EXPECT_TRUE(with("").isSubsetOf(one));
    EXPECT_FALSE(with("claude,git").isSubsetOf(one));
    EXPECT_FALSE(with("git").isSubsetOf(one));
    EXPECT_FALSE(with("Claude").isSubsetOf(one));
    EXPECT_FALSE(with(nullptr).isSubsetOf(one)) << "without the line it may start anything";
    EXPECT_TRUE(with("claude").isSubsetOf(kept(with("git,claude"))));
    EXPECT_EQ(with("claude,git").addedOver(one).describeAdded(), "Programs: git");
    EXPECT_EQ(with(nullptr).addedOver(one).describeAdded(), "Programs");
    EXPECT_EQ(PermissionSet::parse("files,processes", "git").addedOver(one).describeAdded(), "Files, Programs: git");
    EXPECT_EQ(PermissionSet::parse("files,processes", "claude").addedOver(one).describeAdded(), "Files");
}

TEST(ProgramRulesTest, whatWasAllowedBeforeThereWereNamesStaysAllowed) {
    const PermissionSet any = PermissionSet::fromStored("processes");
    EXPECT_TRUE(with(nullptr).isSubsetOf(any));
    EXPECT_TRUE(with("claude").isSubsetOf(any));
    EXPECT_FALSE(with("claude").sameGrant(any)) << "the narrower one is kept from then on";
}

TEST(ProgramRulesTest, withEverythingTheLineOnlyInforms) {
    EXPECT_FALSE(with("claude", "everything").limitsPrograms());
    EXPECT_FALSE(with("claude", nullptr).limitsPrograms());
    EXPECT_EQ(with("claude", "everything").serializePrograms(), std::nullopt);
    EXPECT_TRUE(with("claude", "files").describeUnknownWarning().find("processes") != std::string::npos);
}

class ProgramRulesFileTest: public ::testing::Test {
protected:
    void SetUp() override {
        before = g_getenv("PATH");
        fs::create_directories(dir.path() / "bin");
        program = add(dir.path() / "bin", "xoj-listed");
        g_setenv("PATH", ("relative" G_SEARCHPATH_SEPARATOR_S + (dir.path() / "bin").string()).c_str(), true);
    }
    void TearDown() override { g_setenv("PATH", before.c_str(), true); }

    static fs::path add(const fs::path& folder, const std::string& name) {
#ifdef _WIN32
        const fs::path file = folder / (name + ".exe");
#else
        const fs::path file = folder / name;
#endif
        std::ofstream(file) << "#!/bin/sh\n";
        fs::permissions(file, fs::perms::owner_all);
        return file;
    }
    BackgroundProcess::Request request(const std::string& name) const {
        BackgroundProcess::Request r;
        r.argv = {name, "an argument"};
        r.folder = dir.path();
        return r;
    }

    xoj::test::TempDir dir;
    fs::path program;
    std::string before;
};

TEST_F(ProgramRulesFileTest, theListedNameBecomesTheFileInThePathOfTheApplication) {
    add(dir.path(), "xoj-listed");  // In the working folder: not this one
    auto r = request("xoj-listed");
    ASSERT_EQ(applyProgramRules({"xoj-listed"}, r), std::nullopt);
    EXPECT_TRUE(fs::equivalent(fs::path(std::u8string(r.argv[0].begin(), r.argv[0].end())), program)) << r.argv[0];
    EXPECT_EQ(r.argv[1], "an argument");
}

TEST_F(ProgramRulesFileTest, whatIsNotListedIsNotStarted) {
    add(dir.path() / "bin", "xoj-other");
    for (const std::string& name: {std::string("xoj-other"), program.string(), std::string("./xoj-listed")}) {
        auto r = request(name);
        const auto problem = applyProgramRules({"xoj-listed"}, r);
        ASSERT_TRUE(problem) << name;
        EXPECT_NE(problem->find("programs="), std::string::npos) << *problem;
    }
}

TEST_F(ProgramRulesFileTest, thePathCannotBeChangedForAListedProgram) {
    auto r = request("xoj-listed");
    r.env = {{"PATH", "/tmp"}};
    const auto problem = applyProgramRules({"xoj-listed"}, r);
    ASSERT_TRUE(problem);
    EXPECT_NE(problem->find("env.PATH"), std::string::npos) << *problem;
}

TEST_F(ProgramRulesFileTest, aMissingProgramSaysSo) {
    g_setenv("PATH", "relative", true);
    fs::create_directories(dir.path() / "relative");
    add(dir.path() / "relative", "xoj-listed");
    const fs::path working = fs::current_path();
    fs::current_path(dir.path());
    auto r = request("xoj-listed");
    const auto problem = applyProgramRules({"xoj-listed"}, r);
    fs::current_path(working);
    ASSERT_TRUE(problem) << "a folder of PATH without a full path depends on where one is: " << r.argv[0];
}

}  // namespace

#endif
