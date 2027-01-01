/*
 * Xournal++
 *
 * programs= of plugin.ini: what a plugin may then start, and when the user is asked again. Without a window, so that it
 * also runs on Windows
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "control/actions/ActionDatabase.h"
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
    EXPECT_EQ(with(nullptr).addedOver(one).describeAdded(), "any program");
    EXPECT_EQ(PermissionSet::parse("files,processes").addedOver(one).describeAdded(), "Files, any program");
    // Also the names of a plugin which could not run programs before
    EXPECT_EQ(with("git").addedOver(PermissionSet::fromStored("files")).describeAdded(), "Programs: git");
    EXPECT_EQ(with(nullptr).addedOver(PermissionSet::fromStored("files")).describeAdded(), "Programs");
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

TEST(ProgramRulesTest, moreThanTwelveNamesOrALongerOneIsAProblem) {
    std::string twelve = "p1,p2,p3,p4,p5,p6,p7,p8,p9,p10,p11,p12";
    EXPECT_EQ(with(twelve.c_str()).programsProblem(), "");
    EXPECT_EQ(with((twelve + ",p12,/bin/x").c_str()).programsProblem(), "") << "twelve names";
    EXPECT_NE(with((twelve + ",p13").c_str()).programsProblem().find("more than 12"), std::string::npos);
    EXPECT_EQ(with(std::string(64, 'a').c_str()).programsProblem(), "");
    for (const std::string& longer: {std::string(65, 'a'), "/" + std::string(64, 'a')}) {
        EXPECT_NE(with(longer.c_str()).programsProblem().find("more than 64"), std::string::npos) << longer;
    }
}

TEST(ProgramRulesTest, theQuestionHasOneLineForEachNameAndTheSameWarningForAnyProgram) {
    const auto& table = xoj::plugin::permissionTable();
    const auto& processes = *std::find_if(table.begin(), table.end(),
                                          [](const auto& info) { return info.permission == Permission::PROCESSES; });
    EXPECT_EQ(with("claude,git").questionLine(processes), "Run other programs:\nclaude\ngit");
    EXPECT_EQ(with(nullptr).questionLine(processes), "Run any program");
    EXPECT_EQ(with(nullptr).questionNote(processes), with("claude").questionNote(processes));
    EXPECT_NE(with(nullptr).questionNote(processes), "");
    EXPECT_EQ(with("").questionNote(processes), "") << "nothing can be started";
}

TEST(ProgramRulesTest, theDetailsHaveTheNamesAlsoWithEverythingAndTheVariables) {
    EXPECT_NE(with("claude,git", "everything").describeDetails().find("claude\ngit"), std::string::npos);
    EXPECT_NE(with("claude", nullptr).describeDetails().find("claude"), std::string::npos);
    const PermissionSet set = PermissionSet::parse("processes", "claude", "ANTHROPIC_API_KEY, LC_ALL");
    EXPECT_NE(set.describeDetails().find("ANTHROPIC_API_KEY\nLC_ALL"), std::string::npos) << set.describeDetails();
    EXPECT_TRUE(set.isSubsetOf(kept(with("claude")))) << "another variable is not asked about";
}

TEST(ProgramRulesTest, alsoWithoutPermissionsWhatIsNoNameIsSaid) {
    const std::string warning = PermissionSet::parse(nullptr, "claude,/bin/x").describeUnknownWarning();
    EXPECT_NE(warning.find("/bin/x"), std::string::npos) << warning;
}

TEST(ProgramRulesTest, whatDecidesWhichProgramRunsIsRefusedInAnyCapitalsWhereTheyDoNotCount) {
    for (const char* name: {"PATH", "PATHEXT", "ComSpec", "NoDefaultCurrentDirectoryInExePath", "LD_PRELOAD",
                            "LD_ANYTHING", "DYLD_INSERT_LIBRARIES"}) {
        EXPECT_TRUE(isForbiddenVariable(name, true)) << name;
    }
    for (const char* name: {"Path", "pathext", "COMSPEC", "nodefaultcurrentdirectoryinexepath", "ld_preload"}) {
        EXPECT_TRUE(isForbiddenVariable(name, false)) << name;
        EXPECT_FALSE(isForbiddenVariable(name, true)) << name << " is another variable where capitals count";
    }
    EXPECT_FALSE(isForbiddenVariable("HOME", false));
    EXPECT_FALSE(isForbiddenVariable("PATHS", false));
}

TEST(ProgramRulesTest, theDemoOfGtkIsAProgramWhichOnlyTheUserStarts) {
    EXPECT_TRUE(ActionDatabase::requiresUserAction(Action::DEMO));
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
    ASSERT_EQ(applyProgramRules({"xoj-listed"}, {}, r), std::nullopt);
    EXPECT_TRUE(fs::equivalent(fs::path(std::u8string(r.argv[0].begin(), r.argv[0].end())), program)) << r.argv[0];
    EXPECT_EQ(r.argv[1], "an argument");
}

TEST_F(ProgramRulesFileTest, whatIsNotListedIsNotStarted) {
    add(dir.path() / "bin", "xoj-other");
    for (const std::string& name: {std::string("xoj-other"), program.string(), std::string("./xoj-listed")}) {
        auto r = request(name);
        const auto problem = applyProgramRules({"xoj-listed"}, {}, r);
        ASSERT_TRUE(problem) << name;
        EXPECT_NE(problem->find("programs="), std::string::npos) << *problem;
    }
}

TEST_F(ProgramRulesFileTest, thePathCannotBeChangedForAListedProgram) {
    auto r = request("xoj-listed");
    r.env = {{"PATH", "/tmp"}};
    const auto problem = applyProgramRules({"xoj-listed"}, {}, r);
    ASSERT_TRUE(problem);
    EXPECT_NE(problem->find("env.PATH"), std::string::npos) << *problem;
}

TEST_F(ProgramRulesFileTest, onlyTheVariablesWhichTheLineNamesAreSetOrRemoved) {
    for (const std::optional<std::string>& value: {std::optional<std::string>("x"), std::optional<std::string>()}) {
        auto r = request("xoj-listed");
        r.env = {{"XOJ_NAMED", "x"}, {"XOJ_OTHER", value}};
        const auto problem = applyProgramRules({"xoj-listed"}, {"XOJ_NAMED"}, r);
        ASSERT_TRUE(problem);
        EXPECT_NE(problem->find("env.XOJ_OTHER is not listed under environment="), std::string::npos) << *problem;
    }
    auto r = request("xoj-listed");
    r.env = {{"XOJ_NAMED", "x"}, {"XOJ_OTHER", std::nullopt}};
    EXPECT_EQ(applyProgramRules({"xoj-listed"}, {"XOJ_OTHER", "XOJ_NAMED"}, r), std::nullopt);

    auto listed = request("xoj-listed");
    listed.env = {{"LD_LIBRARY_PATH", "/tmp"}};
    const auto problem = applyProgramRules({"xoj-listed"}, {"LD_LIBRARY_PATH"}, listed);
    ASSERT_TRUE(problem) << "also when it is listed";
    EXPECT_NE(problem->find("env.LD_LIBRARY_PATH cannot be set"), std::string::npos) << *problem;
}

TEST_F(ProgramRulesFileTest, aMissingProgramSaysSo) {
    g_setenv("PATH", "relative", true);
    fs::create_directories(dir.path() / "relative");
    add(dir.path() / "relative", "xoj-listed");
    const fs::path working = fs::current_path();
    fs::current_path(dir.path());
    auto r = request("xoj-listed");
    const auto problem = applyProgramRules({"xoj-listed"}, {}, r);
    fs::current_path(working);
    ASSERT_TRUE(problem) << "a folder of PATH without a full path depends on where one is: " << r.argv[0];
}

}  // namespace

#endif
