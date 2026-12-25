#include "util/FileLock.h"

#include <cerrno>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

FileLock::FileLock(fs::path path, Handle handle): path(std::move(path)), handle(handle) {}

FileLock::FileLock(FileLock&& other) noexcept:
        path(std::move(other.path)), handle(std::exchange(other.handle, std::nullopt)) {}

FileLock& FileLock::operator=(FileLock&& other) noexcept {
    if (this != &other) {
        release();
        this->path = std::move(other.path);
        this->handle = std::exchange(other.handle, std::nullopt);
    }
    return *this;
}

FileLock::~FileLock() { release(); }

#ifdef _WIN32

auto FileLock::tryAcquire(const fs::path& path) -> std::optional<FileLock> {
    // Shared with nobody: nobody else can open it as long as it is open here. Not inherited by child processes.
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }
    return FileLock(path, file);
}

void FileLock::release() {
    if (this->handle) {
        CloseHandle(*this->handle);
        this->handle.reset();
    }
}

void FileLock::remove() && {
    release();  // First: an open file cannot be deleted
    std::error_code ec;
    fs::remove(this->path, ec);
}

#else

auto FileLock::tryAcquire(const fs::path& path) -> std::optional<FileLock> {
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd == -1) {
        return std::nullopt;
    }
    int result = 0;
    do {
        result = ::flock(fd, LOCK_EX | LOCK_NB);
    } while (result == -1 && errno == EINTR);
    if (result == -1) {
        ::close(fd);
        return std::nullopt;
    }
    return FileLock(path, fd);
}

void FileLock::release() {
    if (this->handle) {
        ::close(*this->handle);
        this->handle.reset();
    }
}

void FileLock::remove() && {
    std::error_code ec;
    fs::remove(this->path, ec);
    release();
}

#endif
