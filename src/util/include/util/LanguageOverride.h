/*
 * Xournal++
 *
 * The language chosen in the preferences, over the one of the environment
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>

namespace xoj::util {
/**
 * Sets the environment variable LANGUAGE, which gettext reads. With an empty `language` ("System Default") the variable
 * is left to the user: it gets back what it held before an earlier choice. For the UI thread only.
 */
void overrideLanguage(const std::string& language);
}  // namespace xoj::util
