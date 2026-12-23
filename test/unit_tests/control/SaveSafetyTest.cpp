/*
 * Xournal++
 *
 * What is on disk when saving fails or is interrupted
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <string>

#include <gtest/gtest.h>

#include "util/PathUtil.h"

#include "SaveTestUtils.h"
#include "filesystem.h"

using namespace xoj::test;

namespace {
struct Replacement {
    TempDir dir{"xopp_test_replace_safely"};
    fs::path target = dir.path / "doc.xopp";
    fs::path fresh = dir.path / "doc.xopp.tmp";
    fs::path backup = dir.path / "doc.xopp~";
    Replacement() {
        std::ofstream(target) << "old";
        std::ofstream(fresh) << "new";
    }
};

std::string content(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
}  // namespace

TEST(SaveSafety, TheNameLeadsToACompleteFileAtEveryStepOfAReplacement) {
    for (const bool withBackup: {false, true}) {
        Replacement r;
        auto watched = [&](const fs::path& from, const fs::path& to) {
            EXPECT_EQ(content(r.target), "old") << "before moving " << from << " to " << to;
            const bool moved = Util::safeRenameFile(from, to);
            EXPECT_TRUE(fs::is_regular_file(r.target)) << "after moving " << from << " to " << to;
            return moved;
        };
        EXPECT_EQ(Util::replaceFile(r.fresh, r.target, withBackup ? r.backup : fs::path{}, watched), "");
        EXPECT_EQ(content(r.target), "new");
        EXPECT_FALSE(fs::exists(r.fresh));
        EXPECT_FALSE(fs::exists(r.backup));
    }
}

TEST(SaveSafety, ReplacingThroughASymlinkKeepsTheLink) {
    Replacement r;
    const fs::path link = r.dir.path / "link.xopp";
    std::error_code ec;
    fs::create_symlink(r.target.filename(), link, ec);
    if (ec) {
        GTEST_SKIP() << "no symlinks here: " << ec.message();
    }
    EXPECT_EQ(Util::replaceFile(r.fresh, link, fs::path(link) += "~"), "");
    EXPECT_TRUE(fs::is_symlink(link));
    EXPECT_EQ(content(r.target), "new");
    EXPECT_FALSE(fs::exists(fs::path(link) += "~"));
}

#ifndef _WIN32
TEST(SaveSafety, ReplacingKeepsThePermissions) {
    Replacement r;
    const auto perms = fs::perms::owner_read | fs::perms::owner_write;
    fs::permissions(r.target, perms);
    EXPECT_EQ(Util::replaceFile(r.fresh, r.target, {}), "");
    EXPECT_EQ(fs::status(r.target).permissions(), perms);
}
#endif
