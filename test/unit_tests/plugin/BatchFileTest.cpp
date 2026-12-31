/*
 * Xournal++
 *
 * Arguments which would run commands through a batch file of Windows are refused
 *
 * @license GNU GPLv2 or later
 */

#include <set>
#include <string>

#include <glib.h>
#include <gtest/gtest.h>

#include "plugin/process/BatchFile.h"

namespace {

std::optional<std::string> found(const std::string& program, const std::set<std::string>& files) {
    const std::string path = std::string("/one") + G_SEARCHPATH_SEPARATOR_S + "\"/two\"";
    const auto file = findProgram(program, "/here", path,
                                  [&](const fs::path& f) { return files.contains(f.generic_string()); });
    return file ? std::make_optional(file->generic_string()) : std::nullopt;
}

/// Whether the argument is refused, with these files around
bool refused(const std::string& program, const std::string& argument, const std::set<std::string>& files = {}) {
    return batchFileProblem({program, "plain", argument}, found(program, files).value_or(program)).has_value();
}

TEST(BatchFileTest, everySignWhichCmdReadsIsRefused) {
    for (const char sign: std::string("\"%!^&|<>\r\n")) {
        EXPECT_TRUE(refused("tool.bat", std::string("a") + sign + "b")) << static_cast<int>(sign);
    }
    EXPECT_FALSE(refused("tool.bat", "lecture (1).pdf, a=b; c:\\d 'e' $f"));
}

TEST(BatchFileTest, onlyABatchFileIsOne) {
    EXPECT_TRUE(refused("C:\\Program Files (x86)\\x.CMD", "&"));
    EXPECT_TRUE(refused("tool.bat. .", "&")) << "Windows leaves out the dots and spaces at the end";
    EXPECT_FALSE(refused("tool.exe", "&", {"/here/tool.exe", "/here/tool.exe.bat"}));
    EXPECT_FALSE(refused("tool.bat.exe", "&"));
    EXPECT_FALSE(refused("batch", "&"));
    EXPECT_TRUE(batchFileProblem({"C:\\R&D\\tool.bat", "plain"}, "C:\\R&D\\tool.bat")) << "the path is read too";
    EXPECT_FALSE(batchFileProblem({"tool", "plain"}, "C:\\R&D\\tool.exe"));
}

TEST(BatchFileTest, theFileWhichIsStartedIsFound) {
    // As npm installs it
    EXPECT_EQ(found("claude", {"/one/claude", "/one/claude.cmd", "/one/claude.ps1"}), "/one/claude.cmd");
    EXPECT_EQ(found("claude", {"/two/claude.cmd"}), "/two/claude.cmd") << "a folder of PATH may be quoted";
    EXPECT_EQ(found("claude", {"/here/claude.bat", "/one/claude.exe"}), "/here/claude.bat");
    EXPECT_EQ(found("claude", {"/one/claude.exe", "/one/claude.cmd"}), "/one/claude.exe");
    EXPECT_EQ(found("python3.11", {"/one/python3.11.bat"}), std::nullopt) << "a name with a dot is taken as it is";
    EXPECT_EQ(found("./sub/claude", {"/here/./sub/claude.cmd"}), "/here/./sub/claude.cmd");
    EXPECT_EQ(found("./sub/claude", {"/one/sub/claude.cmd"}), std::nullopt) << "a path is not looked for in PATH";
    EXPECT_EQ(found("claude", {}), std::nullopt);
    EXPECT_TRUE(refused("claude", "&", {"/one/claude", "/one/claude.cmd"}));
}

}  // namespace
