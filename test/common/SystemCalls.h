/*
 * Xournal++
 *
 * Lets a test do something at the moment when the program calls the system, which another program would have to hit
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#ifndef _WIN32

#include <functional>

namespace xoj::test {

/// Before the next flock() of this program, once. Calls which are made meanwhile are not noticed
extern std::function<void()> beforeFlock;

/// Before each pread(), unlinkat() and mkdirat(), in the thread which calls it. To be set while no other thread works
extern std::function<void()> onRead;
extern std::function<void(const char* name)> onUnlink;
extern std::function<void(const char* name)> onMakeFolder;

}  // namespace xoj::test

#endif
