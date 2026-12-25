/*
 * Xournal++
 *
 * The LANGUAGE of the user survives "System Default"
 *
 * @license GNU GPLv2 or later
 */

#include <string>

#include <glib.h>
#include <gtest/gtest.h>

#include "util/LanguageOverride.h"

using xoj::util::overrideLanguage;

namespace {
std::string language() {
    const char* value = g_getenv("LANGUAGE");
    return value ? value : "(unset)";
}
}  // namespace

TEST(LanguageOverride, theUsersVariableIsOnlyReplacedByAChosenLanguage) {
    const char* saved = g_getenv("LANGUAGE");
    const std::string original = saved ? saved : "";
    const bool wasSet = saved != nullptr;

    overrideLanguage("");  // Whatever an earlier test chose

    g_setenv("LANGUAGE", "de_AT:de", TRUE);
    overrideLanguage("");
    EXPECT_EQ(language(), "de_AT:de");
    overrideLanguage("fr");
    EXPECT_EQ(language(), "fr");
    overrideLanguage("it");
    EXPECT_EQ(language(), "it");
    overrideLanguage("");
    EXPECT_EQ(language(), "de_AT:de") << "back to System Default";

    g_unsetenv("LANGUAGE");
    overrideLanguage("");
    EXPECT_EQ(language(), "(unset)");
    overrideLanguage("fr");
    overrideLanguage("");
    EXPECT_EQ(language(), "(unset)");

    if (wasSet) {
        g_setenv("LANGUAGE", original.c_str(), TRUE);
    }
}
