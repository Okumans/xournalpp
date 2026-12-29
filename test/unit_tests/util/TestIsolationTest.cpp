/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * @license GNU GPLv2 or later
 */

#include <gio/gio.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "util/PathUtil.h"

#include "filesystem.h"

#ifndef _WIN32
// Tests write files of fixed names there, and several test programs run at the same time (see xdg_isolation.cpp)
TEST(TestIsolation, theTemporaryFolderIsOfThisProcessOnly) {
    const fs::path folder = Util::fromGFilename(g_get_tmp_dir());
    EXPECT_EQ(folder, Util::fromGFilename(g_getenv("TMPDIR")));
    EXPECT_EQ(folder, fs::temp_directory_path());
    EXPECT_EQ(folder.parent_path(), Util::fromGFilename(g_getenv("XDG_CONFIG_HOME")).parent_path());
}

// The tests of links and their gestures do open them, as the program does
TEST(TestIsolation, aLinkDoesNotOpenTheBrowserOfTheDeveloper) {
    for (const char* scheme: {"http", "https", "mailto"}) {
        SCOPED_TRACE(scheme);
        GAppInfo* app = g_app_info_get_default_for_uri_scheme(scheme);
        ASSERT_TRUE(app);
        EXPECT_STREQ(g_app_info_get_id(app), "xopp-test-nothing.desktop");
        g_object_unref(app);
    }
}
#endif
