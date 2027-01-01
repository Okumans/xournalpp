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

}  // namespace xoj::test

#endif
