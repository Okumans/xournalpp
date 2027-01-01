/*
 * Xournal++
 *
 * Files which are replaced together: all of them, or none
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "util/ReplacementSet.h"

#include "filesystem.h"

#ifndef _WIN32
#include <unistd.h>
#endif

namespace {
using xoj::util::ReplacementSet;

std::string content(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

class ReplacementSetTest: public ::testing::Test {
protected:
    void SetUp() override {
        gchar* tmp = g_dir_make_tmp("xoj-replacement-set-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);
    }
    void TearDown() override {
        std::error_code ec;
        for (const auto& entry: fs::recursive_directory_iterator(dir, ec)) {
            if (!entry.is_symlink()) {
                fs::permissions(entry.path(), fs::perms::owner_all, fs::perm_options::add, ec);
            }
        }
        fs::remove_all(dir, ec);
    }

    std::set<std::string> files() const {
        std::set<std::string> names;
        for (const auto& entry: fs::directory_iterator(dir)) {
            names.insert(entry.path().filename().string());
        }
        return names;
    }

    void old(const std::string& name) { std::ofstream(dir / name) << "old " << name; }

    /// The set with "new <name>" written for each name
    void fill(ReplacementSet& set, const std::vector<std::string>& names) {
        for (const auto& name: names) {
            ASSERT_EQ(set.add(dir / name), "");
            std::ofstream(set.lastPath()) << "new " << name;
        }
    }

    /// The replacement of the file of this name fails
    ReplacementSet::Operations failingAt(const std::string& name) {
        auto operations = ReplacementSet::Operations::standard();
        operations.rename = [rename = operations.rename, name](const fs::path& from, const fs::path& to) {
            const bool goingBack = from.string().find(".previous-") != std::string::npos;
            return (goingBack || to.filename() != name) && rename(from, to);
        };
        return operations;
    }

    fs::path dir;
};

TEST_F(ReplacementSetTest, allFilesAreReplacedAndNothingElseStays) {
    old("a");
    old("c");
    ReplacementSet set;
    fill(set, {"a", "b", "c"});
    EXPECT_EQ(content(dir / "a"), "old a") << "nothing before commit()";
    EXPECT_EQ(set.commit(), "");
    for (const char* name: {"a", "b", "c"}) {
        EXPECT_EQ(content(dir / name), std::string("new ") + name);
    }
    EXPECT_EQ(files(), (std::set<std::string>{"a", "b", "c"}));
}

TEST_F(ReplacementSetTest, withoutCommitAndAfterRemoveLastNoTemporaryFileStays) {
    old("a");
    {
        ReplacementSet set;
        fill(set, {"a", "b", "c"});
        set.removeLast();
        EXPECT_EQ(files().size(), 3U);  // a, its temporary file and that of b
    }
    EXPECT_EQ(files(), (std::set<std::string>{"a"}));
}

TEST_F(ReplacementSetTest, aFailedReplacementPutsTheOldFilesBackAndRemovesTheNewOnes) {
    old("a");
    old("c");
    old("d");
    ReplacementSet set(failingAt("c"));
    fill(set, {"a", "b", "c", "d"});
    const std::string error = set.commit();
    EXPECT_NE(error.find("c\""), std::string::npos) << error;
    EXPECT_EQ(error.find(".previous-"), std::string::npos) << error;
    for (const char* name: {"a", "c", "d"}) {
        EXPECT_EQ(content(dir / name), std::string("old ") + name);
    }
    EXPECT_EQ(files(), (std::set<std::string>{"a", "c", "d"}));
}

TEST_F(ReplacementSetTest, ifGoingBackFailsTooTheOldContentStaysAndIsNamed) {
    old("a");
    old("c");
    old("d");
    auto operations = ReplacementSet::Operations::standard();
    operations.rename = [rename = operations.rename](const fs::path& from, const fs::path& to) {
        const bool goingBack = from.string().find(".previous-") != std::string::npos;
        return !goingBack && to.filename() != "c" && rename(from, to);
    };
    ReplacementSet set(operations);
    fill(set, {"a", "b", "c", "d"});
    const std::string error = set.commit();

    std::string kept;
    for (const auto& name: files()) {
        if (name.find(".previous-") != std::string::npos) {
            EXPECT_TRUE(kept.empty()) << "only what was replaced is kept";
            kept = name;
        }
    }
    ASSERT_FALSE(kept.empty()) << error;
    EXPECT_EQ(content(dir / kept), "old a");
    EXPECT_NE(error.find((dir / kept).string()), std::string::npos) << error;
    EXPECT_EQ(files(), (std::set<std::string>{"a", kept, "c", "d"}));
}

TEST_F(ReplacementSetTest, allIsOnTheDiskBeforeTheFirstReplacement) {
    old("a");
    std::vector<std::string> log;
    auto operations = ReplacementSet::Operations::standard();
    operations.sync = [&log](const fs::path& file) {
        log.push_back("sync " + content(file));
        return true;
    };
    operations.rename = [&log, rename = operations.rename](const fs::path& from, const fs::path& to) {
        log.push_back("rename " + to.filename().string());
        return rename(from, to);
    };
    ReplacementSet set(operations);
    fill(set, {"a", "b", "c"});
    EXPECT_EQ(set.commit(), "");
    ASSERT_EQ(log.size(), 6U);
    EXPECT_EQ((std::vector<std::string>(log.begin(), log.begin() + 3)),
              (std::vector<std::string>{"sync new a", "sync new b", "sync new c"}));
    EXPECT_EQ((std::vector<std::string>(log.begin() + 3, log.end())),
              (std::vector<std::string>{"rename a", "rename b", "rename c"}));
}

TEST_F(ReplacementSetTest, whatCannotBeSyncedReplacesNothing) {
    old("a");
    old("b");
    auto operations = ReplacementSet::Operations::standard();
    operations.sync = [](const fs::path& file) { return content(file) != "new b"; };
    ReplacementSet set(operations);
    fill(set, {"a", "b"});
    EXPECT_NE(set.commit(), "");
    EXPECT_EQ(content(dir / "a"), "old a");
    EXPECT_EQ(content(dir / "b"), "old b");
    EXPECT_EQ(files(), (std::set<std::string>{"a", "b"}));
}

TEST_F(ReplacementSetTest, theOldFileIsKeptByAHardLinkAndTheLastOneNotAtAll) {
    old("a");
    old("b");
    auto operations = ReplacementSet::Operations::standard();
    std::vector<std::uintmax_t> names;
    operations.rename = [this, &names, rename = operations.rename](const fs::path& from, const fs::path& to) {
        names = names.empty() ?
                        std::vector<std::uintmax_t>{fs::hard_link_count(dir / "a"), fs::hard_link_count(dir / "b")} :
                        names;
        return rename(from, to);
    };
    ReplacementSet set(operations);
    fill(set, {"a", "b"});
    EXPECT_EQ(set.commit(), "");
    EXPECT_EQ(names, (std::vector<std::uintmax_t>{2, 1}));
}

TEST_F(ReplacementSetTest, aSingleFileNeedsNoCopy) {
    old("a");
    int linked = 0;
    auto operations = ReplacementSet::Operations::standard();
    operations.hardLink = [&linked, link = operations.hardLink](const fs::path& file, const fs::path& name) {
        ++linked;
        return link(file, name);
    };
    ReplacementSet set(operations);
    fill(set, {"a"});
    EXPECT_EQ(set.commit(), "");
    EXPECT_EQ(linked, 0);
    EXPECT_EQ(content(dir / "a"), "new a");
}

TEST_F(ReplacementSetTest, withoutHardLinksACopyIsKept) {
    old("a");
    old("c");
    auto operations = failingAt("c");
    operations.hardLink = [](const fs::path&, const fs::path&) { return false; };
    ReplacementSet set(operations);
    fill(set, {"a", "b", "c"});
    EXPECT_NE(set.commit(), "");
    EXPECT_EQ(content(dir / "a"), "old a");
    EXPECT_EQ(files(), (std::set<std::string>{"a", "c"}));
}

TEST_F(ReplacementSetTest, anOldFileWhichCannotBeKeptLeavesAllAsTheyWere) {
#ifndef _WIN32
    if (geteuid() == 0) {
        GTEST_SKIP() << "root reads everything";
    }
#endif
    old("a");
    old("b");
    old("c");
    fs::permissions(dir / "b", fs::perms::owner_write);
    auto operations = ReplacementSet::Operations::standard();
    operations.hardLink = [](const fs::path&, const fs::path&) { return false; };
    ReplacementSet set(operations);
    fill(set, {"a", "b", "c"});
    const std::string error = set.commit();
    EXPECT_NE(error.find("b\""), std::string::npos) << error;
    fs::permissions(dir / "b", fs::perms::owner_all);
    for (const char* name: {"a", "b", "c"}) {
        EXPECT_EQ(content(dir / name), std::string("old ") + name);
    }
    EXPECT_EQ(files(), (std::set<std::string>{"a", "b", "c"}));
}

TEST_F(ReplacementSetTest, aReadOnlyTargetIsRefusedBeforeTheFirstReplacement) {
#ifndef _WIN32
    if (geteuid() == 0) {
        GTEST_SKIP() << "root writes read-only files";
    }
#endif
    old("a");
    old("b");
    old("c");
    fs::permissions(dir / "c", fs::perms::owner_read);
    {
        ReplacementSet set;
        EXPECT_NE(set.add(dir / "c"), "");
    }
    // Read-only only once the others are written
    fs::permissions(dir / "c", fs::perms::owner_all);
    ReplacementSet set;
    fill(set, {"a", "b", "c"});
    fs::permissions(dir / "c", fs::perms::owner_read);
    const std::string error = set.commit();
    EXPECT_NE(error.find("read-only"), std::string::npos) << error;
    for (const char* name: {"a", "b", "c"}) {
        EXPECT_EQ(content(dir / name), std::string("old ") + name);
    }
    EXPECT_EQ(files(), (std::set<std::string>{"a", "b", "c"}));
}

#ifndef _WIN32
TEST_F(ReplacementSetTest, linksStayLinksAlsoWhenGoingBack) {
    old("real");
    old("z");
    fs::create_symlink("real", dir / "link");
    {
        ReplacementSet set(failingAt("z"));
        fill(set, {"link", "z"});
        EXPECT_NE(set.commit(), "");
        EXPECT_TRUE(fs::is_symlink(dir / "link"));
        EXPECT_EQ(content(dir / "real"), "old real");
    }
    ReplacementSet set;
    fill(set, {"link", "z"});
    EXPECT_EQ(set.commit(), "");
    EXPECT_TRUE(fs::is_symlink(dir / "link"));
    EXPECT_EQ(content(dir / "real"), "new link");
    EXPECT_EQ(files(), (std::set<std::string>{"link", "real", "z"}));
}

TEST_F(ReplacementSetTest, twoLinksToOneFileGoBackWithoutLeftovers) {
    old("real");
    old("z");
    fs::create_symlink("real", dir / "one");
    fs::create_symlink("real", dir / "two");
    ReplacementSet set(failingAt("z"));
    fill(set, {"one", "two", "z"});
    EXPECT_NE(set.commit(), "");
    EXPECT_EQ(content(dir / "real"), "old real");
    EXPECT_EQ(files(), (std::set<std::string>{"one", "real", "two", "z"}));
}
#endif

TEST_F(ReplacementSetTest, aFileWhichIsOpenElsewhereHasASentenceOfItsOwn) {
    old("notes.docx");
    auto operations = failingAt("notes.docx");
    operations.openElsewhere = [](const fs::path& file) { return file.filename() == "notes.docx"; };
    ReplacementSet set(operations);
    fill(set, {"notes.docx"});
    EXPECT_EQ(set.commit(), "\"notes.docx\" is open in another program.");
    EXPECT_EQ(content(dir / "notes.docx"), "old notes.docx");
    EXPECT_EQ(files(), (std::set<std::string>{"notes.docx"}));
}

}  // namespace
