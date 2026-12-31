/*
 * Xournal++
 *
 * For death tests, which tell their child process numbers on its command line
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <locale>

namespace xoj::test {
/**
 * googletest writes the numbers in the global locale, and cannot read "4,500". On Windows, where they are process ids
 * and handles, every child died of that: before the test began, so that EXPECT_DEATH passed whatever it tested.
 */
class DeathTestLocale {
public:
    DeathTestLocale() = default;
    ~DeathTestLocale() { std::locale::global(this->before); }
    DeathTestLocale(const DeathTestLocale&) = delete;
    DeathTestLocale& operator=(const DeathTestLocale&) = delete;

private:
    std::locale before = std::locale::global(std::locale::classic());
};
}  // namespace xoj::test
