/*
 * Xournal++
 *
 * A lock which one program takes while another one deletes its file
 *
 * @license GNU GPLv2 or later
 */

#include <optional>
#include <system_error>
#include <utility>

#include <gtest/gtest.h>

#include "util/FileLock.h"

#include "FolderLinks.h"
#include "SystemCalls.h"
#include "TempDir.h"

namespace {

#ifndef _WIN32  // There an open file cannot be deleted

/// Otherwise two programs would have the same lock: the first one a file without a name, the second one a new one
TEST(FileLockTest, aLockWhoseFileIsDeletedWhileItIsTakenIsNotTaken) {
    const xoj::test::TempDir temp;
    const fs::path path = temp / "a.lock";
    bool other = false;
    xoj::test::beforeFlock = [&]() {
        auto lock = FileLock::tryAcquire(path);
        other = lock.has_value();
        std::move(*lock).remove();
    };
    const auto lock = FileLock::tryAcquire(path);
    EXPECT_TRUE(other);
    EXPECT_TRUE(lock);
    EXPECT_TRUE(fs::exists(path));
    EXPECT_FALSE(FileLock::tryAcquire(path));
}

/// The one who made the new file has the lock
TEST(FileLockTest, aLockWhoseFileIsReplacedWhileItIsTakenBelongsToTheOther) {
    const xoj::test::TempDir temp;
    const fs::path path = temp / "a.lock";
    std::optional<FileLock> other;
    xoj::test::beforeFlock = [&]() {
        fs::remove(path);
        other = FileLock::tryAcquire(path);
    };
    EXPECT_FALSE(FileLock::tryAcquire(path));
    EXPECT_TRUE(other);
}

TEST(FileLockTest, aLinkIsNoLock) {
    const xoj::test::TempDir temp;
    ASSERT_TRUE(xoj::test::makeLink(temp / "elsewhere", temp / "a.lock"));
    EXPECT_FALSE(FileLock::tryAcquire(temp / "a.lock"));
    EXPECT_FALSE(fs::exists(temp / "elsewhere"));
}

#else

/// What others rely on there
TEST(FileLockTest, theFileOfALockCannotBeDeleted) {
    const xoj::test::TempDir temp;
    const auto lock = FileLock::tryAcquire(temp / "a.lock");
    ASSERT_TRUE(lock);
    std::error_code ec;
    fs::remove(temp / "a.lock", ec);
    EXPECT_TRUE(ec);
    EXPECT_TRUE(fs::exists(temp / "a.lock"));
}

#endif

}  // namespace
