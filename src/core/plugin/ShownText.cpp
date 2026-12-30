/*
 * Xournal++
 *
 * Lua API: texts of a script which are shown
 *
 * @license GNU GPLv2 or later
 */

#include "ShownText.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>    // for replace_if
#include <string_view>  // for string_view

#include <glib.h>  // for g_utf8_validate, g_utf8_make_valid

#include "util/raii/CStringWrapper.h"  // for OwnedCString

std::string xoj::plugin::api::shownText(const char* text, size_t length, size_t maxLetters, bool keepLines) {
    std::string clean(text, length);
    if (!keepLines) {
        std::replace_if(clean.begin(), clean.end(), [](char c) { return static_cast<unsigned char>(c) < ' '; }, ' ');
    }
    if (!g_utf8_validate(clean.data(), static_cast<gssize>(clean.size()), nullptr)) {
        clean = xoj::util::OwnedCString::assumeOwnership(
                        g_utf8_make_valid(clean.data(), static_cast<gssize>(clean.size())))
                        .get();
    }
    if (clean.size() > maxLetters && g_utf8_strlen(clean.c_str(), -1) > static_cast<glong>(maxLetters)) {
        clean.resize(static_cast<size_t>(g_utf8_offset_to_pointer(clean.c_str(), static_cast<glong>(maxLetters)) -
                                         clean.c_str()));
        clean += "\u2026";
    }
    if (!keepLines) {
        // They begin a new line as well
        for (const std::string_view separator: {"\u0085", "\u2028", "\u2029"}) {
            for (size_t at = clean.find(separator); at != std::string::npos; at = clean.find(separator, at)) {
                clean.replace(at, separator.size(), " ");
            }
        }
    }
    return clean;
}

#endif
