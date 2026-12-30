/*
 * Xournal++
 *
 * Lua API: texts of a script which are shown
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <string>   // for string

namespace xoj::plugin::api {

/**
 * A text which can be shown: valid UTF-8 of at most `maxLetters`, cut with "…".
 * @param keepLines false: one line, so that control characters and line breaks become spaces
 */
std::string shownText(const char* text, size_t length, size_t maxLetters, bool keepLines);

}  // namespace xoj::plugin::api
