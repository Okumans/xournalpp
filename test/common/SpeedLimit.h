/*
 * Xournal++
 *
 * Limits on how long something may take
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define XOJ_TEST_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)
#define XOJ_TEST_SANITIZED 1
#endif
#endif

namespace xoj::test {
/// A sanitizer makes everything several times slower: a limit in seconds says nothing about the code then
#ifdef XOJ_TEST_SANITIZED
inline constexpr bool SPEED_LIMITS = false;
#else
inline constexpr bool SPEED_LIMITS = true;
#endif
}  // namespace xoj::test
