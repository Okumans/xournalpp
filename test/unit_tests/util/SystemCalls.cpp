#include "SystemCalls.h"

#ifndef _WIN32

#include <utility>

#include <dlfcn.h>

// The header of the system is not included: its declaration differs between systems (noexcept)

std::function<void()> xoj::test::beforeFlock;

/// The linker takes this one instead of that of the system library
extern "C" int flock(int fd, int operation) {
    if (const auto call = std::exchange(xoj::test::beforeFlock, nullptr)) {
        call();
    }
    static const auto real = reinterpret_cast<int (*)(int, int)>(dlsym(RTLD_NEXT, "flock"));
    return real(fd, operation);
}

#endif
