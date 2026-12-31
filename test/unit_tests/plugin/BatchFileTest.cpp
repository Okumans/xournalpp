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

/// Whether the argument is refused, with these files around
bool refused(const std::string& program, const std::string& argument, const std::set<std::string>& files = {}) {
    const std::string path = std::string("/one") + G_SEARCHPATH_SEPARATOR_S + "/two";
    return batchFileProblem({program, "plain", argument}, "/here", path,
                            [&](const fs::path& file) { return files.contains(file.generic_string()); })
            .has_value();
}

TEST(BatchFileTest, everySignWhichCmdReadsIsRefused) {
    for (const char sign: std::string("\"%!^&|<>()\r\n")) {
        EXPECT_TRUE(refused("tool.bat", std::string("a") + sign + "b")) << static_cast<int>(sign);
    }
    EXPECT_FALSE(refused("tool.bat", "plain words, a=b; c:\\d 'e' $f"));
}

TEST(BatchFileTest, onlyABatchFileIsOne) {
    EXPECT_TRUE(refused("C:\\Program Files (x86)\\x.CMD", "&"));
    EXPECT_TRUE(refused("tool.bat. .", "&")) << "Windows leaves out the dots and spaces at the end";
    EXPECT_FALSE(refused("tool.exe", "&", {"/here/tool.exe", "/here/tool.exe.bat"})) << "the name as it is comes first";
    EXPECT_FALSE(refused("tool.bat.exe", "&"));
    EXPECT_FALSE(refused("batch", "&")) << "there is nothing of this name: it is not started anyway";
}

TEST(BatchFileTest, theFileWhichWouldRunDecides) {
    EXPECT_TRUE(refused("claude", "&", {"/two/claude.cmd"}));
    EXPECT_TRUE(refused("claude", "&", {"/here/claude.bat", "/one/claude.exe"}));
    EXPECT_FALSE(refused("claude", "&", {"/one/claude.exe", "/two/claude.cmd"}));
    EXPECT_FALSE(refused("claude", "&", {"/one/claude.exe", "/one/claude.cmd"}));
    EXPECT_TRUE(refused("python3.11", "&", {"/one/python3.11.bat"}));
    EXPECT_TRUE(refused("./sub/claude", "&", {"/here/./sub/claude.cmd"}));
    EXPECT_FALSE(refused("./sub/claude", "&", {"/one/sub/claude.cmd"})) << "a path is not looked for in PATH";
}

}  // namespace
