/*
 * Xournal++
 *
 * Tests of where the thumbnailer looks for the icon of the application.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <vector>

#include <gtest/gtest.h>

#include "xoj-preview-extractor/ThumbnailerHelpers.h"

#include "filesystem.h"

TEST(ThumbnailerIconDirsTest, theUsersDataFolderIsSearchedBeforeTheSystems) {
    const std::vector<fs::path> expected{fs::path("home") / ".icons", fs::path("data") / "icons",
                                         fs::path("system") / "icons", fs::path("/usr/share/pixmaps")};
    EXPECT_EQ(xoj::thumbnailer::appIconBaseDirs("home", "data", "system"), expected);
}
