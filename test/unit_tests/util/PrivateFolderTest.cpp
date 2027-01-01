/*
 * Xournal++
 *
 * The folder of a job: nothing outside of it is read, written or deleted, whatever lies in it, and it goes away
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "util/FileLock.h"
#include "util/PrivateFolder.h"
#include "util/raii/CStringWrapper.h"

#include "FolderLinks.h"
#include "SystemCalls.h"
#include "TempDir.h"
#include "filesystem.h"

#ifndef _WIN32
#include <csignal>

#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <sched.h>
#include <sys/mount.h>
#endif

namespace {

using xoj::test::makeLink;
using xoj::util::PrivateFolder;
using Names = std::vector<std::string>;

constexpr const char* SECRET = "a secret of the user";

void put(const fs::path& file, const std::string& text) { std::ofstream(file, std::ios::binary) << text; }
std::string get(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
}
size_t countIn(const fs::path& folder) {
    return static_cast<size_t>(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
}

/// A name as create() gives it
std::string newName() {
    return std::string("job-") + xoj::util::OwnedCString::assumeOwnership(g_uuid_string_random()).get();
}
void removeLeftovers(const fs::path& parent) { PrivateFolder::removeLeftovers(parent, false); }

class PrivateFolderTest: public ::testing::Test {
protected:
    void SetUp() override {
        fs::create_directory(outside);
        put(outside / "secret.txt", SECRET);
        make();
    }
    void make() {
        std::error_code ec;
        folder = PrivateFolder::create(parent, ec);
        ASSERT_TRUE(folder) << ec.message();
    }
    /// What can be read under this name, or "(none)"
    std::string read(const std::string& name) const {
        std::error_code ec;
        const auto file = folder->open(name, ec);
        if (!file) {
            EXPECT_EQ(ec, std::errc::no_such_file_or_directory) << name << ": " << ec.message();
            return "(none)";
        }
        std::string text(1000, '\0');
        text.resize(file->read(0, text.data(), text.size(), ec));
        EXPECT_FALSE(ec) << ec.message();
        return text;
    }
    bool write(const std::string& name, const std::string& text) const {
        std::error_code ec;
        const auto file = folder->openForWriting(name, ec);
        EXPECT_NE(file.has_value(), static_cast<bool>(ec)) << name;
        return file && !file->append(text.data(), text.size());
    }
    Names list() const { return folder->list(std::atomic<bool>(false)); }
    void expectNothingOutsideHappened() const {
        EXPECT_EQ(get(outside / "secret.txt"), SECRET);
        EXPECT_EQ(countIn(outside), 1U);
    }

    xoj::test::TempDir temp;
    const fs::path outside = temp / "outside";
    const fs::path parent = temp / "jobs";
    std::unique_ptr<PrivateFolder> folder;
};

TEST_F(PrivateFolderTest, filesAreWrittenReadAndListed) {
    EXPECT_TRUE(write("b.txt", "one"));
    EXPECT_TRUE(write("b.txt", " two"));
    EXPECT_TRUE(write("media/deep/a.txt", "three"));
    EXPECT_EQ(read("b.txt"), "one two");
    EXPECT_EQ(read("media/deep/a.txt"), "three");
    EXPECT_EQ(get(folder->pathOf("media/deep/a.txt")), "three");
    EXPECT_EQ(list(), (Names{"b.txt", "media/deep/a.txt"}));
    EXPECT_EQ(read("c.txt"), "(none)");
    EXPECT_EQ(read("media"), "(none)");
}

TEST_F(PrivateFolderTest, twoFoldersHaveNothingInCommon) {
    EXPECT_TRUE(write("a", "1"));
    const auto first = std::move(folder);
    make();
    EXPECT_NE(first->path(), folder->path());
    EXPECT_EQ(read("a"), "(none)");
}

TEST_F(PrivateFolderTest, aNameCannotLeadOut) {
    fs::create_directory(folder->path() / "in");
    const std::string full = (outside / "secret.txt").string();
    for (const std::string& name:
         {std::string("../../outside/secret.txt"), std::string("in/../../../outside/secret.txt"), full, std::string(),
          std::string("."), std::string(".."), std::string("in/.."), std::string("/"), std::string("in/"),
          std::string("in//a"), std::string("a\0b", 3)}) {
        EXPECT_EQ(read(name), "(none)") << name;
        EXPECT_FALSE(write(name, "x")) << name;
    }
#ifdef _WIN32
    for (const char* name: {"..\\..\\outside\\secret.txt", "in\\a", "C:secret.txt", "a:stream"}) {
        EXPECT_EQ(read(name), "(none)") << name;
        EXPECT_FALSE(write(name, "x")) << name;
    }
#endif
    EXPECT_EQ(list(), Names());
    expectNothingOutsideHappened();
}

TEST_F(PrivateFolderTest, aLinkIsNoFile) {
    if (!makeLink(outside / "secret.txt", folder->path() / "evil.md")) {
        GTEST_SKIP() << "links cannot be made here";
    }
    ASSERT_EQ(get(folder->path() / "evil.md"), SECRET);
    EXPECT_EQ(read("evil.md"), "(none)");
    EXPECT_FALSE(write("evil.md", "x"));
    EXPECT_EQ(list(), Names());
    expectNothingOutsideHappened();
}

/// Otherwise a file would be made where the link leads to
TEST_F(PrivateFolderTest, aLinkToAFileWhichDoesNotExistIsNotWrittenTo) {
    if (!makeLink(outside / "new.txt", folder->path() / "evil.md")) {
        GTEST_SKIP() << "links cannot be made here";
    }
    EXPECT_FALSE(write("evil.md", "x"));
    expectNothingOutsideHappened();
}

TEST_F(PrivateFolderTest, aLinkIsNoFolderOnTheWay) {
    ASSERT_TRUE(write("in/a.txt", "a"));
    if (!makeLink(outside, folder->path() / "media") || !makeLink(outside, folder->path() / "in" / "media")) {
        GTEST_SKIP() << "links cannot be made here";
    }
    for (const std::string media: {"media", "in/media"}) {
        EXPECT_EQ(read(media + "/secret.txt"), "(none)");
        EXPECT_FALSE(write(media + "/secret.txt", "x"));
        EXPECT_FALSE(write(media + "/new.txt", "x"));
        EXPECT_FALSE(write(media + "/new/new.txt", "x"));
    }
    EXPECT_EQ(list(), (Names{"in/a.txt"}));
    expectNothingOutsideHappened();
}

/// Such a file is not a link and lies in the folder. Only it is in another place as well
TEST_F(PrivateFolderTest, aSecondNameOfAFileElsewhereIsNoFile) {
    std::error_code ec;
    fs::create_hard_link(outside / "secret.txt", folder->path() / "evil.md", ec);
    if (ec) {
        GTEST_SKIP() << "there are no hard links here";
    }
    EXPECT_EQ(read("evil.md"), "(none)");
    EXPECT_FALSE(write("evil.md", "x"));
    EXPECT_EQ(list(), Names());
    folder.reset();
    expectNothingOutsideHappened();
}

/// Whoever looks at the name first and opens it then would be too late
TEST_F(PrivateFolderTest, aLinkWhichComesAtAnyMomentIsNotFollowed) {
    ASSERT_TRUE(write("media/secret.txt", "mine"));
    const fs::path media = folder->path() / "media";
    if (!makeLink(outside, folder->path() / "link")) {
        GTEST_SKIP() << "links cannot be made here";
    }
    std::atomic<bool> stop = false;
    std::atomic<int> changes = 0;
    std::thread other([&]() {
        std::error_code ec;
        while (!stop) {
            // On Windows it cannot be moved while it is used
            fs::rename(media, folder->path() / "kept", ec);
            if (!ec) {
                fs::rename(folder->path() / "link", media, ec);
                fs::rename(media, folder->path() / "link", ec);
                fs::rename(folder->path() / "kept", media, ec);
                ++changes;
            }
        }
    });
#ifdef _WIN32
    constexpr int MOST = 2000;  // There each takes longer
#else
    constexpr int MOST = 200000;
#endif
    int found = 0;
    for (int i = 0; i < 2000 || (changes < 200 && i < MOST); ++i) {
        std::error_code ec;
        if (const auto file = folder->open("media/secret.txt", ec)) {
            std::string text(100, '\0');
            text.resize(file->read(0, text.data(), text.size(), ec));
            ++found;
            if (text != "mine") {
                ADD_FAILURE() << "read: " << text;
                break;
            }
        }
        if (i % 20 == 0) {
            if (const auto file = folder->openForWriting("media/other.txt", ec)) {
                EXPECT_FALSE(file->append("x", 1));
            }
        }
    }
    stop = true;
    other.join();
    EXPECT_GT(found, 0);
#ifndef _WIN32  // There it may never find a moment
    EXPECT_GT(changes, 0);
#endif
    expectNothingOutsideHappened();
}

#ifndef __APPLE__  // There a name in other capitals leads to the same file, which is still one of the folder
TEST_F(PrivateFolderTest, capitalsCountOnEverySystem) {
    ASSERT_TRUE(write("Media/a.txt", "a"));
    EXPECT_EQ(read("Media/A.txt"), "(none)");
    EXPECT_EQ(read("media/a.txt"), "(none)");
#ifdef _WIN32
    EXPECT_FALSE(write("Media/A.txt", "b"));
    EXPECT_FALSE(write("media/a.txt", "b"));
#endif
    EXPECT_EQ(read("Media/a.txt"), "a");
}
#endif

/// Nothing is sent to a printer, and nothing waits for a key
TEST_F(PrivateFolderTest, aDeviceIsNoFile) {
    for (const char* name: {"nul", "con", "aux.txt", "com1"}) {
#ifdef _WIN32
        EXPECT_FALSE(write(name, name)) << name;
        EXPECT_EQ(read(name), "(none)");
#else
        EXPECT_TRUE(write(name, name)) << name;  // A program may have made such a file
        EXPECT_EQ(read(name), name);
#endif
    }
    const fs::path path = folder->path();
    folder.reset();
    EXPECT_FALSE(fs::exists(path));
}

TEST_F(PrivateFolderTest, whatIsANameOnWindowsIsKnownOnEverySystem) {
    using xoj::util::isNameOnWindows;
    for (const char* name: {"a.png", "nula", "com", "com10", "lptx", "a b", ".hidden", "ä", "console.txt", "x.nul"}) {
        EXPECT_TRUE(isNameOnWindows(name)) << name;
    }
    for (const char* name: {"",    ".",       "..",      "a.",   "a ",       "a:b",  "a\\b",      "a/b",   "a*",
                            "a?",  "a\"",     "<",       ">",    "|",        "\n",   "\x1f",      "nul",   "NUL.txt",
                            "Con", "aux .md", "prn.a.b", "com1", "COM9.txt", "lpt0", "com\u00b9", "conin$"}) {
        EXPECT_FALSE(isNameOnWindows(name)) << name;
    }
}

#ifndef _WIN32
TEST_F(PrivateFolderTest, aPipeIsNotWaitedFor) {
    ASSERT_EQ(::mkfifo((folder->path() / "pipe").c_str(), 0600), 0);
    EXPECT_EQ(read("pipe"), "(none)");
    EXPECT_FALSE(write("pipe", "x"));
    EXPECT_EQ(list(), Names());
    std::error_code ec;
    EXPECT_FALSE(xoj::util::OpenFile::openChosen(folder->path() / "pipe", ec));
}

TEST_F(PrivateFolderTest, nobodyElseCanLookInside) {
    EXPECT_EQ(fs::status(folder->path()).permissions(), fs::perms::owner_all);
}

TEST_F(PrivateFolderTest, aFolderWithoutRightsIsDeleted) {
    ASSERT_TRUE(write("a/b/c", "x"));
    const fs::path path = folder->path();
    fs::permissions(path / "a" / "b", fs::perms::none);
    fs::permissions(path / "a", fs::perms::owner_read);
    fs::permissions(path, fs::perms::none);
    folder.reset();
    EXPECT_FALSE(fs::exists(path));
    EXPECT_EQ(countIn(parent), 0U);
}
#endif

TEST_F(PrivateFolderTest, aFileWhichTheUserHasChosenMayBeALink) {
    std::error_code ec;
    EXPECT_TRUE(xoj::util::OpenFile::openChosen(outside / "secret.txt", ec));
    EXPECT_FALSE(xoj::util::OpenFile::openChosen(outside, ec));
    if (makeLink(outside / "secret.txt", temp / "chosen.md")) {
        EXPECT_TRUE(xoj::util::OpenFile::openChosen(temp / "chosen.md", ec));
    }
}

TEST_F(PrivateFolderTest, theFolderIsDeletedAndNothingOutside) {
    ASSERT_TRUE(write("a/b/c.txt", "x"));
    ASSERT_TRUE(write("locked.txt", "x"));
    fs::permissions(folder->path() / "locked.txt", fs::perms::owner_read);
    makeLink(outside, folder->path() / "link");
    makeLink(outside, folder->path() / "a" / "link");
    makeLink(outside / "secret.txt", folder->path() / "a" / "b" / "link.txt");
    makeLink(outside / "nowhere", folder->path() / "broken");
    EXPECT_EQ(countIn(parent), 2U);
    folder.reset();
    EXPECT_EQ(countIn(parent), 0U);
    expectNothingOutsideHappened();
}

/// More levels than files can be open, and a longer path than the system takes
TEST_F(PrivateFolderTest, aDeepFolderIsDeleted) {
#ifdef _WIN32
    constexpr int LEVELS = 101;  // Each takes longer there, and 260 letters are a long path
#else
    constexpr int LEVELS = 1200;
#endif
    std::string name;
    Names expected;
    for (int i = 0; i < LEVELS; ++i) {
        name += "deep/";
        if (i % 100 == 0) {
            EXPECT_TRUE(write(name + "a.txt", "x"));
            EXPECT_TRUE(write(name + "side/b.txt", "x"));
            expected.push_back(name + "a.txt");
            expected.push_back(name + "side/b.txt");
        }
    }
    std::sort(expected.begin(), expected.end());
    EXPECT_EQ(list(), expected);
    folder.reset();
    EXPECT_EQ(countIn(parent), 0U);
}

TEST_F(PrivateFolderTest, whatAKilledProgramLeftIsDeletedLater) {
    // As it is after a kill: the system has released the lock
    const std::string first = newName();
    fs::create_directories(parent / first / "media");
    put(parent / first / "media" / "a.txt", "x");
    makeLink(outside, parent / first / "link");
    put(parent / (first + ".lock"), "");
    put(parent / (newName() + ".lock"), "");  // Killed before it made the folder
    fs::create_directory(parent / newName());
    ASSERT_TRUE(write("a.txt", "x"));
    removeLeftovers(parent);
    EXPECT_EQ(read("a.txt"), "x") << "its program is running";
    EXPECT_EQ(countIn(parent), 2U);
    expectNothingOutsideHappened();
    removeLeftovers(temp / "nowhere");
    EXPECT_FALSE(fs::exists(temp / "nowhere"));
}

/// It runs at every start, for every user
TEST_F(PrivateFolderTest, whatMayNotBeOursIsLeftThere) {
    for (const char* name: {"other", "job-application", "job-1", "job-", "job-12345678-1234-1234-1234-12345678901"}) {
        fs::create_directory(parent / name);
        put(parent / name / "letter.odt", "x");
        put(parent / (std::string(name) + ".lock"), "");
    }
    put(parent / "job-notes.txt", "x");
    put(parent / newName(), "x");                              // No folder
    const bool links = makeLink(outside, parent / newName());  // Made by nobody of us
    removeLeftovers(parent);
    for (const char* name: {"other", "job-application", "job-1", "job-"}) {
        EXPECT_EQ(get(parent / name / "letter.odt"), "x") << name;
    }
    EXPECT_EQ(countIn(parent), links ? 15U : 14U);
    expectNothingOutsideHappened();
}

/// Somebody has moved it to another disk, or it leads to what belongs to something else
TEST_F(PrivateFolderTest, aLinkIsNoPlaceForTheFolders) {
    const fs::path link = temp / "link";
    if (!makeLink(parent, link)) {
        GTEST_SKIP() << "links cannot be made here";
    }
    const std::string name = newName();
    fs::create_directory(parent / name);
    put(parent / (name + ".lock"), "");
    removeLeftovers(link);
    EXPECT_EQ(countIn(parent), 4U);
    std::error_code ec;
    EXPECT_FALSE(PrivateFolder::create(link, ec));
    EXPECT_TRUE(ec);
    EXPECT_EQ(countIn(parent), 4U);
    // Before its folder: that of GCC on Windows tries for ever to delete a link to a folder which is gone
    EXPECT_TRUE(fs::remove(link, ec)) << ec.message();
}

/// The lock too: it was beside the folder only as long as the program stayed where it was started
TEST_F(PrivateFolderTest, aRelativePlaceDoesNotMoveWithTheProgram) {
    fs::create_directories(temp / "a");
    fs::create_directories(temp / "b");
    const xoj::test::CurrentPath before(temp / "a");
    std::error_code ec;
    auto own = PrivateFolder::create("jobs", ec);
    ASSERT_TRUE(own) << ec.message();
    EXPECT_TRUE(own->path().is_absolute());
    const xoj::test::CurrentPath after(temp / "b");
    own.reset();
    EXPECT_EQ(countIn(temp / "a" / "jobs"), 0U);
    EXPECT_EQ(countIn(temp / "b"), 0U);
}

TEST_F(PrivateFolderTest, lookingForLeftoversCanBeStopped) {
    fs::create_directory(parent / newName());
    put(parent / (newName() + ".lock"), "");
    PrivateFolder::removeLeftovers(parent, true);
    EXPECT_EQ(countIn(parent), 4U);
#ifndef _WIN32
    // Also inside of a large folder
    const std::string name = newName();
    fs::create_directory(parent / name);
    for (int i = 0; i < 20; ++i) {
        put(parent / name / std::to_string(i), "x");
    }
    std::atomic<bool> stop = false;
    int deleted = 0;
    xoj::test::onUnlink = [&](const char* file) { stop = stop || (std::string(file).size() < 3 && ++deleted == 5); };
    PrivateFolder::removeLeftovers(parent, stop);
    xoj::test::onUnlink = nullptr;
    EXPECT_EQ(countIn(parent / name), 15U);
#endif
    removeLeftovers(parent);
    EXPECT_EQ(countIn(parent), 2U);
}

#ifdef _WIN32
/// They cannot be opened by that name. And "no name" was once taken for the folder itself, which went on for ever
TEST_F(PrivateFolderTest, namesWhichWindowsDoesNotLikeAreNotListed) {
    const std::wstring path = L"\\\\?\\" + fs::path(folder->path()).make_preferred().wstring();
    ASSERT_TRUE(write("in/a.txt", "a"));
    for (const wchar_t* name: {L"\\aux", L"\\b.", L"\\in\\nul"}) {
        ASSERT_TRUE(CreateDirectoryW((path + name).c_str(), nullptr));
        const HANDLE file =
                CreateFileW((path + name + L"\\c.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        ASSERT_NE(file, INVALID_HANDLE_VALUE);
        CloseHandle(file);
    }
    const HANDLE file = CreateFileW((path + L"\\in\\com1").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    ASSERT_NE(file, INVALID_HANDLE_VALUE);
    CloseHandle(file);
    std::atomic<bool> stop = false;
    std::atomic<bool> ended = false;
    std::thread guard([&]() {
        for (int i = 0; i < 100 && !ended; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        stop = true;
    });
    EXPECT_EQ(folder->list(stop), (Names{"in/a.txt"}));
    ended = true;
    guard.join();
    folder.reset();
    EXPECT_EQ(countIn(parent), 0U);
}
#endif

#ifndef _WIN32
/// Another program which starts right then must not take the folder away, now or later
TEST_F(PrivateFolderTest, aStartMeanwhileDoesNotDisturb) {
    xoj::test::beforeFlock = [this]() { removeLeftovers(parent); };
    std::error_code ec;
    const auto own = PrivateFolder::create(parent, ec);
    ASSERT_TRUE(own) << ec.message();
    removeLeftovers(parent);
    EXPECT_TRUE(fs::exists(own->path()));
}

TEST_F(PrivateFolderTest, aLockWhichAStartHasForAMomentIsNoReasonToFail) {
    std::vector<FileLock> others;
    xoj::test::beforeFlock = [&]() {
        for (const auto& entry: fs::directory_iterator(parent)) {
            if (entry.path().extension() == ".lock") {
                if (auto lock = FileLock::tryAcquire(entry.path())) {
                    others.push_back(std::move(*lock));
                }
            }
        }
    };
    std::error_code ec;
    EXPECT_TRUE(PrivateFolder::create(parent, ec)) << ec.message();
    EXPECT_EQ(others.size(), 1U);
}

/// Without its lock a folder looks like one which was left behind
TEST_F(PrivateFolderTest, aFolderIsNotThereBeforeItsLock) {
    size_t before = 0;
    xoj::test::beforeFlock = [&]() { before = countIn(parent); };
    std::error_code ec;
    const auto own = PrivateFolder::create(parent, ec);
    ASSERT_TRUE(own);
    EXPECT_EQ(before, 3U) << "the two of the first folder, and the new lock";
}
#endif

#ifdef __linux__
/// A program of a job can mount something in its folder, and be killed
TEST_F(PrivateFolderTest, whatIsMountedInAFolderIsNotTouched) {
    const std::string left = newName();
    const std::string mounted = newName();
    fs::create_directories(parent / left / "a" / "b" / "mnt");
    fs::create_directories(parent / left / "mnt");
    fs::create_directories(parent / left / "drive");
    fs::create_directory(parent / mounted);
    put(parent / left / "a" / "b" / "x.txt", "x");
    fs::create_directories(outside / "deep" / "er");
    put(outside / "deep" / "er" / "b.txt", "b");
    fs::permissions(outside, fs::perms::owner_all | fs::perms::group_read);

    // In a process of its own, which alone sees the mounts
    const std::string uid = std::to_string(::getuid()) + " " + std::to_string(::getuid()) + " 1";
    const std::string gid = std::to_string(::getgid()) + " " + std::to_string(::getgid()) + " 1";
    constexpr int NOT_ALLOWED = 77;
    const pid_t child = ::fork();
    ASSERT_NE(child, -1);
    if (child == 0) {
        const auto bind = [&](const fs::path& where) {
            return ::mount(outside.c_str(), where.c_str(), nullptr, MS_BIND, nullptr) == 0;
        };
        if (::unshare(CLONE_NEWUSER | CLONE_NEWNS) != 0) {
            ::_exit(NOT_ALLOWED);
        }
        put("/proc/self/setgroups", "deny");
        put("/proc/self/uid_map", uid);
        put("/proc/self/gid_map", gid);
        (void)folder.release();  // That one is open outside of this process, where nothing is mounted
        const bool isPrivate = ::mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) == 0;
        make();
        fs::create_directory(folder->path() / "mnt");
        if (!isPrivate || !bind(parent / left / "mnt") || !bind(parent / left / "a" / "b" / "mnt") ||
            !bind(parent / mounted) || !bind(folder->path() / "mnt") ||
            ::mount("none", (parent / left / "drive").c_str(), "tmpfs", 0, nullptr) != 0) {
            ::_exit(NOT_ALLOWED);
        }
        put(parent / left / "drive" / "c.txt", "c");
        EXPECT_EQ(get(folder->path() / "mnt" / "secret.txt"), SECRET);
        EXPECT_EQ(read("mnt/secret.txt"), "(none)");
        EXPECT_FALSE(write("mnt/new.txt", "x"));
        EXPECT_EQ(list(), Names());
        removeLeftovers(parent);
        EXPECT_EQ(get(parent / left / "drive" / "c.txt"), "c");
        EXPECT_FALSE(fs::exists(parent / left / "a"));
        folder.reset();
        ::_exit(HasFailure() ? 1 : 0);
    }
    int result = 0;
    ASSERT_EQ(::waitpid(child, &result, 0), child);
    ASSERT_TRUE(WIFEXITED(result));
    if (WEXITSTATUS(result) != NOT_ALLOWED) {
        EXPECT_EQ(WEXITSTATUS(result), 0) << "see the failures above";
    }
    EXPECT_EQ(get(outside / "secret.txt"), SECRET);
    EXPECT_EQ(get(outside / "deep" / "er" / "b.txt"), "b");
    EXPECT_EQ(countIn(outside), 2U);
    EXPECT_EQ(fs::status(outside).permissions(), fs::perms::owner_all | fs::perms::group_read);
    if (WEXITSTATUS(result) == NOT_ALLOWED) {
        GTEST_SKIP() << "nothing can be mounted here";
    }
}
#endif

#ifndef _WIN32
TEST_F(PrivateFolderTest, aKilledProgramLeavesAFolderWhichIsFound) {
    folder.reset();
    int ready[2];
    ASSERT_EQ(::pipe(ready), 0);
    const pid_t child = ::fork();
    ASSERT_NE(child, -1);
    if (child == 0) {
        std::error_code ec;
        const auto own = PrivateFolder::create(parent, ec);
        const auto file = own->openForWriting("a/b.txt", ec);
        const char byte = file ? 'y' : 'n';
        (void)!::write(ready[1], &byte, 1);
        ::pause();
        ::_exit(0);
    }
    char byte = 0;
    ASSERT_EQ(::read(ready[0], &byte, 1), 1);
    EXPECT_EQ(byte, 'y');
    removeLeftovers(parent);
    EXPECT_EQ(countIn(parent), 2U) << "it is still running";
    ::kill(child, SIGKILL);
    ::waitpid(child, nullptr, 0);
    EXPECT_EQ(countIn(parent), 2U);
    removeLeftovers(parent);
    EXPECT_EQ(countIn(parent), 0U);
    ::close(ready[0]);
    ::close(ready[1]);
}
#endif

TEST_F(PrivateFolderTest, aFolderWhichCannotBeMadeIsAnError) {
    std::error_code ec;
    EXPECT_FALSE(PrivateFolder::create(outside / "secret.txt" / "jobs", ec));
    EXPECT_TRUE(ec);
}

TEST_F(PrivateFolderTest, aChangedFileHasAnotherStamp) {
    ASSERT_TRUE(write("a", "1"));
    std::error_code ec;
    auto file = folder->open("a", ec);
    const auto before = file->stamp();
    EXPECT_EQ(file->stamp(), before);
    ASSERT_TRUE(write("a", "2"));
    EXPECT_NE(file->stamp(), before);
    // Another file in its place, of the same size
    const auto grown = file->stamp();
    file.reset();  // Windows does not replace an open file
    put(folder->path() / "b", "12");
    fs::rename(folder->path() / "b", folder->path() / "a", ec);
    ASSERT_FALSE(ec) << ec.message();
    EXPECT_NE(folder->open("a", ec)->stamp(), grown);
}

}  // namespace
