/*
 * Xournal++
 *
 * Files which are replaced together: all of them, or none
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <chrono>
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
#ifdef _WIN32
#include <memory>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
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

    /// As a coarse clock does for files which are written shortly after each other
    static void sameTime(const fs::path& file) { fs::last_write_time(file, fs::file_time_type{std::chrono::hours(1)}); }

    /// For file systems without hard links, and for the tests to run on one
    static bool noHardLinks(const fs::path&, const fs::path&) { return false; }

    bool canHardLink() const {
        std::ofstream(dir / "probe") << "";
        std::error_code ec;
        fs::create_hard_link(dir / "probe", dir / "probe2", ec);
        std::error_code ignored;
        fs::remove(dir / "probe", ignored);
        fs::remove(dir / "probe2", ignored);
        return !ec;
    }

    /// The names which kept files have
    std::vector<std::string> keptFiles() const {
        std::vector<std::string> names;
        for (const auto& name: files()) {
            if (name.find(".previous-") != std::string::npos) {
                names.push_back(name);
            }
        }
        return names;
    }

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
    EXPECT_EQ(kept.rfind("a.previous-", 0), 0U) << "not hidden: " << kept;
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
    operations.hardLink = noHardLinks;
    operations.rename = [&log, rename = operations.rename](const fs::path& from, const fs::path& to) {
        log.push_back("rename " + to.filename().string());
        return rename(from, to);
    };
    ReplacementSet set(operations);
    fill(set, {"a", "b", "c"});
    EXPECT_EQ(set.commit(), "");
    // The copy of "old a" is synced too
    EXPECT_EQ(log, (std::vector<std::string>{"sync new a", "sync new b", "sync new c", "sync old a", "rename a",
                                             "rename b", "rename c"}));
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
    if (!canHardLink()) {
        GTEST_SKIP() << "no hard links here";
    }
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
#ifdef _WIN32
    // No permission makes a file unreadable here: another program holds it, sharing nothing
    std::string error;
    {
        const HANDLE b = CreateFileW((dir / "b").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                     FILE_ATTRIBUTE_NORMAL, nullptr);
        ASSERT_NE(b, INVALID_HANDLE_VALUE);
        const std::unique_ptr<void, decltype(&CloseHandle)> held(b, &CloseHandle);
        error = set.commit();
    }
    EXPECT_NE(error.find("is open in another program"), std::string::npos) << error;
#else
    const std::string error = set.commit();
#endif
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

TEST_F(ReplacementSetTest, noFileOfAKeptNameIsEverEmptyOrHalfWritten) {
    old("a");
    old("c");
    auto operations = failingAt("c");
    operations.hardLink = [](const fs::path&, const fs::path& name) {
        EXPECT_FALSE(fs::exists(name)) << "no placeholder under the name";
        return false;
    };
    operations.sync = [this](const fs::path& file) {
        EXPECT_TRUE(keptFiles().empty()) << "the copy gets its name once it is whole, while writing " << file;
        return true;
    };
    ReplacementSet set(operations);
    fill(set, {"a", "b", "c"});
    EXPECT_NE(set.commit(), "");
}

TEST_F(ReplacementSetTest, theCopyHasTheDateOfTheOldFile) {
    old("a");
    old("c");
    const auto date = fs::last_write_time(dir / "a") - std::chrono::hours(1000);
    fs::last_write_time(dir / "a", date);
    auto operations = failingAt("c");
    operations.hardLink = noHardLinks;
    ReplacementSet set(operations);
    fill(set, {"a", "c"});
    EXPECT_NE(set.commit(), "");
    EXPECT_EQ(fs::last_write_time(dir / "a"), date);
}

TEST_F(ReplacementSetTest, aCopyWhichCannotBeStoredLeavesNothingBehind) {
    old("a");
    old("b");
    auto operations = ReplacementSet::Operations::standard();
    operations.hardLink = noHardLinks;
    operations.sync = [](const fs::path& file) { return content(file) != "old a"; };  // A full disk
    ReplacementSet set(operations);
    fill(set, {"a", "b"});
    EXPECT_NE(set.commit(), "");
    EXPECT_EQ(content(dir / "a"), "old a");
    EXPECT_EQ(files(), (std::set<std::string>{"a", "b"}));
}

TEST_F(ReplacementSetTest, aFileWhichAppearsWhileTheOthersAreSyncedComesBack) {
    old("a");
    old("c");
    auto operations = failingAt("c");
    operations.sync = [this](const fs::path& file) {
        if (content(file) == "new c") {
            old("b");  // Another program
        }
        return true;
    };
    ReplacementSet set(operations);
    fill(set, {"a", "b", "c"});
    EXPECT_NE(set.commit(), "");
    EXPECT_EQ(content(dir / "b"), "old b");
    EXPECT_EQ(files(), (std::set<std::string>{"a", "b", "c"}));
}

TEST_F(ReplacementSetTest, aFileWhichAppearsDuringTheReplacingComesBack) {
    old("a");
    old("c");
    auto operations = failingAt("c");
    operations.rename = [this, rename = operations.rename](const fs::path& from, const fs::path& to) {
        if (to.filename() == "a" && from.string().find(".previous-") == std::string::npos) {
            old("b");  // Another program, after all was looked at
        }
        return rename(from, to);
    };
    ReplacementSet set(operations);
    fill(set, {"a", "b", "c"});
    EXPECT_NE(set.commit(), "");
    EXPECT_EQ(content(dir / "b"), "old b");
}

TEST_F(ReplacementSetTest, aNewFileWhichAnotherProgramHasWrittenSinceIsNotRemoved) {
    old("c");
    auto operations = failingAt("c");
    operations.rename = [this, rename = operations.rename](const fs::path& from, const fs::path& to) {
        if (to.filename() == "c") {
            std::ofstream(dir / "a") << "made by another program";
        }
        return rename(from, to);
    };
    ReplacementSet set(operations);
    fill(set, {"a", "c"});
    const std::string error = set.commit();
    EXPECT_EQ(content(dir / "a"), "made by another program");
    EXPECT_NE(error.find((dir / "a").string()), std::string::npos) << error;
}

TEST_F(ReplacementSetTest, aReplacementWhichWasDoneThoughReportedAsFailedLosesNothing) {
    for (const std::string lie: {"a", "c"}) {  // One of the middle, and the last one
        SCOPED_TRACE(lie);
        old("a");
        old("b");
        old("c");
        auto operations = ReplacementSet::Operations::standard();
        operations.rename = [rename = operations.rename, lie](const fs::path& from, const fs::path& to) {
            return rename(from, to) && to.filename() != lie;
        };
        ReplacementSet set(operations);
        fill(set, {"a", "b", "c"});
        EXPECT_EQ(set.commit(), "");
        for (const char* name: {"a", "b", "c"}) {
            EXPECT_EQ(content(dir / name), std::string("new ") + name);
        }
        EXPECT_EQ(files(), (std::set<std::string>{"a", "b", "c"}));
    }
}

// Old and new content of the same size, written in the same step of the clock: the old file must not pass for the new
TEST_F(ReplacementSetTest, aFailedReplacementIsNoSuccessThoughTheOldFileHasTheSameSizeAndTime) {
    for (const std::vector<std::string>& names: {std::vector<std::string>{"a"}, {"b", "a"}, {"a", "b"}}) {
        SCOPED_TRACE(names.front() + std::to_string(names.size()));
        old("a");
        old("b");
        sameTime(dir / "a");
        sameTime(dir / "b");
        ReplacementSet set(failingAt("a"));
        for (const auto& name: names) {
            ASSERT_EQ(set.add(dir / name), "");
            std::ofstream(set.lastPath()) << "new " << name;
            sameTime(set.lastPath());
        }
        EXPECT_NE(set.commit(), "");
        EXPECT_EQ(content(dir / "a"), "old a");
        EXPECT_EQ(content(dir / "b"), "old b");
        EXPECT_EQ(files(), (std::set<std::string>{"a", "b"}));
    }
}

TEST_F(ReplacementSetTest, aFileWhichAnotherProgramPutThereIsNotRemovedThoughItHasTheSameSizeAndTime) {
    old("c");
    auto operations = failingAt("c");
    operations.rename = [this, rename = operations.rename](const fs::path& from, const fs::path& to) {
        if (to.filename() == "c") {
            std::ofstream(dir / "theirs") << "its a";  // As long as "new a"
            sameTime(dir / "theirs");
            fs::rename(dir / "theirs", dir / "a");
        }
        return rename(from, to);
    };
    ReplacementSet set(operations);
    ASSERT_EQ(set.add(dir / "a"), "");
    std::ofstream(set.lastPath()) << "new a";
    sameTime(set.lastPath());
    ASSERT_EQ(set.add(dir / "c"), "");
    std::ofstream(set.lastPath()) << "longer than the old c";
    const std::string error = set.commit();
    EXPECT_EQ(content(dir / "a"), "its a");
    EXPECT_NE(error.find((dir / "a").string()), std::string::npos) << error;
}

// A network folder may have done what it reports as failed. If the file system does not tell which file is where, that
// cannot be told apart from a failure: all goes back, this file too
TEST_F(ReplacementSetTest, whereFilesCannotBeToldApartAReportedFailureGoesBack) {
    for (const bool done: {true, false}) {
        SCOPED_TRACE(done);
        old("a");
        old("b");
        auto operations = ReplacementSet::Operations::standard();
        operations.identify = [](const fs::path&) { return std::nullopt; };
        operations.rename = [done, rename = operations.rename](const fs::path& from, const fs::path& to) {
            const bool fails = to.filename() == "a" && from.string().find(".previous-") == std::string::npos;
            if (!fails) {
                return rename(from, to);
            }
            if (done) {
                EXPECT_TRUE(rename(from, to));
            }
            return false;
        };
        ReplacementSet set(operations);
        fill(set, {"a", "b"});
        EXPECT_NE(set.commit(), "");
        EXPECT_EQ(content(dir / "a"), "old a");
        EXPECT_EQ(content(dir / "b"), "old b");
        EXPECT_EQ(files(), (std::set<std::string>{"a", "b"}));
    }
}

TEST_F(ReplacementSetTest, whatAnotherProgramWroteDuringAFailedReplacementStaysAndTheOldContentToo) {
    old("a");
    old("b");
    auto operations = failingAt("a");
    operations.rename = [this, rename = operations.rename](const fs::path& from, const fs::path& to) {
        if (to.filename() == "a") {
            std::ofstream(dir / "theirs") << "written by another program";
            fs::rename(dir / "theirs", dir / "a");
        }
        return rename(from, to);
    };
    ReplacementSet set(operations);
    fill(set, {"a", "b"});
    const std::string error = set.commit();
    EXPECT_EQ(content(dir / "a"), "written by another program");
    ASSERT_EQ(keptFiles().size(), 1U) << error;
    EXPECT_EQ(content(dir / keptFiles().front()), "old a");
    EXPECT_NE(error.find((dir / keptFiles().front()).string()), std::string::npos) << error;
}

// A file which has another number once it is in place (copied there, or a file system which numbers by place) is still
// the one which this export put there
TEST_F(ReplacementSetTest, aNewFileWhichGotANewNumberWhenMovedIsRemovedWhenGoingBack) {
    old("c");
    auto operations = failingAt("c");
    operations.rename = [rename = operations.rename](const fs::path& from, const fs::path& to) {
        if (to.filename() != "a") {
            return rename(from, to);
        }
        const auto time = fs::last_write_time(from);
        fs::copy_file(from, to);
        fs::last_write_time(to, time);
        return fs::remove(from);
    };
    ReplacementSet set(operations);
    fill(set, {"a", "c"});
    EXPECT_NE(set.commit(), "");
    EXPECT_EQ(files(), (std::set<std::string>{"c"}));
}

TEST_F(ReplacementSetTest, whatCannotBeRemovedIsNamed) {
    old("a");
    old("c");
    auto operations = failingAt("c");
    operations.remove = [](const fs::path&) { return false; };
    ReplacementSet set(operations);
    fill(set, {"b", "a", "c"});
    // "a" is put back; "b" is new and stays
    const std::string error = set.commit();
    EXPECT_NE(error.find("These new files were not removed:\n" + (dir / "b").string()), std::string::npos) << error;
}

TEST_F(ReplacementSetTest, aCopyOfAFileWhichWasNotReplacedAndCannotBeRemovedIsNamed) {
    old("a");
    old("c");
    auto operations = failingAt("a");
    operations.remove = [](const fs::path&) { return false; };
    ReplacementSet set(operations);
    fill(set, {"a", "c"});
    const std::string error = set.commit();
    ASSERT_EQ(keptFiles().size(), 1U);
    EXPECT_NE(error.find("These copies could not be removed:\n" + (dir / keptFiles().front()).string()),
              std::string::npos)
            << error;
}

TEST_F(ReplacementSetTest, aFileWhichCannotBeKeptBecauseItIsOpenElsewhereSaysSo) {
    old("a");
    old("b");
    auto operations = ReplacementSet::Operations::standard();
    operations.hardLink = noHardLinks;
    operations.sync = [](const fs::path& file) { return content(file) != "old a"; };
    operations.openElsewhere = [](const fs::path& file) { return file.filename() == "a"; };
    ReplacementSet set(operations);
    fill(set, {"a", "b"});
    EXPECT_EQ(set.commit(), "\"a\" is open in another program.");
}

TEST_F(ReplacementSetTest, aFolderAsTargetIsLeftAloneAndAMissingFolderIsSaid) {
    fs::create_directory(dir / "sub");
    old("a");
    ReplacementSet set;
    ASSERT_EQ(set.add(dir / "sub"), "");
    EXPECT_EQ(set.lastPath(), dir / "sub") << "written to directly, as a pipe";
    fill(set, {"a"});
    EXPECT_EQ(set.commit(), "");
    EXPECT_TRUE(fs::is_directory(dir / "sub"));
    EXPECT_NE(set.add(dir / "no" / "a").find("does not exist"), std::string::npos);
    EXPECT_EQ(files(), (std::set<std::string>{"a", "sub"}));
}

#ifndef _WIN32
TEST_F(ReplacementSetTest, twoLinksToAFileWhichWasNotThereLeaveNothing) {
    old("z");
    fs::create_symlink("real", dir / "one");
    fs::create_symlink("real", dir / "two");
    ReplacementSet set(failingAt("z"));
    fill(set, {"one", "two", "z"});
    EXPECT_NE(set.commit(), "");
    EXPECT_EQ(files(), (std::set<std::string>{"one", "two", "z"}));
}

TEST_F(ReplacementSetTest, theSentenceForAnOpenFileAsksAboutTheFileTheLinkLeadsTo) {
    old("real");
    fs::create_symlink("real", dir / "link");
    auto operations = failingAt("real");
    operations.openElsewhere = [](const fs::path& file) { return file.filename() == "real"; };
    ReplacementSet set(operations);
    fill(set, {"link"});
    EXPECT_EQ(set.commit(), "\"link\" is open in another program.");
}
#endif

}  // namespace
