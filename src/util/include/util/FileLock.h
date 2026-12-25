/*
 * Xournal++
 *
 * A file which a running process holds for itself
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>

#include "filesystem.h"  // for path

/**
 * Held until this object is gone or the process has ended, however it ends: the system releases it. So it tells a
 * running process from one that was killed, which a process id cannot, as ids are given out again.
 */
class FileLock final {
public:
    /// Creates the file if there is none. Nothing if another object holds it, or if it cannot be locked at all.
    static std::optional<FileLock> tryAcquire(const fs::path& path);

    FileLock(FileLock&& other) noexcept;
    FileLock& operator=(FileLock&& other) noexcept;
    ~FileLock();

    /// Deletes the file and releases it
    void remove() &&;

private:
#ifdef _WIN32
    using Handle = void*;  // HANDLE
#else
    using Handle = int;
#endif
    FileLock(fs::path path, Handle handle);
    void release();

    fs::path path;
    std::optional<Handle> handle;
};
