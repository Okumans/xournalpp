#include "SystemCalls.h"

#ifndef _WIN32

#include <utility>

#include <dlfcn.h>
#include <sys/types.h>

// The headers of the system are not included: their declarations differ between systems (noexcept)

std::function<void()> xoj::test::beforeFlock;
std::function<void()> xoj::test::onRead;
std::function<void(const char*)> xoj::test::onUnlink;
std::function<void(const char*)> xoj::test::onMakeFolder;

// The linker takes these instead of those of the system library

extern "C" int flock(int fd, int operation) {
    if (const auto call = std::exchange(xoj::test::beforeFlock, nullptr)) {
        call();
    }
    static const auto real = reinterpret_cast<int (*)(int, int)>(dlsym(RTLD_NEXT, "flock"));
    return real(fd, operation);
}

// The name which the program calls with large offsets on 32 bits
#ifdef __USE_FILE_OFFSET64
#define PREAD pread64
#define PREAD_NAME "pread64"
#else
#define PREAD pread
#define PREAD_NAME "pread"
#endif
extern "C" ssize_t PREAD(int fd, void* to, size_t size, off_t offset) {
    if (xoj::test::onRead) {
        xoj::test::onRead();
    }
    static const auto real = reinterpret_cast<ssize_t (*)(int, void*, size_t, off_t)>(dlsym(RTLD_NEXT, PREAD_NAME));
    return real(fd, to, size, offset);
}

extern "C" int unlinkat(int folder, const char* name, int flags) {
    if (xoj::test::onUnlink) {
        xoj::test::onUnlink(name);
    }
    static const auto real = reinterpret_cast<int (*)(int, const char*, int)>(dlsym(RTLD_NEXT, "unlinkat"));
    return real(folder, name, flags);
}

extern "C" int mkdirat(int folder, const char* name, mode_t mode) {
    if (xoj::test::onMakeFolder) {
        xoj::test::onMakeFolder(name);
    }
    static const auto real = reinterpret_cast<int (*)(int, const char*, mode_t)>(dlsym(RTLD_NEXT, "mkdirat"));
    return real(folder, name, mode);
}

#endif
