/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Redirects the XDG base directories of the test process into a throw-away directory before anything else runs.
 * Tests create real Controls, which load and save settings.xml; running a test binary directly (as CI does) must never
 * touch the developer's own ~/.config, ~/.local/share, ~/.local/state or ~/.cache. This complements the environment
 * that ctest sets. TMPDIR gets a private directory too, so tests that write fixed file names to the temp directory
 * (e.g. the save/reload round trips in LoadHandlerTest) cannot race against each other when ctest runs them in
 * parallel. Desktop portals are turned off as well: with them, a file dialog of a test opens on the developer's own
 * desktop. A link which a test opens goes to a program which does nothing, not to the browser of the developer. Every
 * test starts with empty directories: a Control saves its settings, and the page and zoom of its
 * document, which the next test would load.
 *
 * @license GNU GPLv2 or later
 */

#include <cstdlib>
#include <filesystem>
#include <system_error>

#include <glib.h>
#include <gtest/gtest.h>

namespace {

std::filesystem::path& isolatedRoot() {
    static std::filesystem::path root;
    return root;
}

void removeIsolatedRoot() {
    std::error_code ec;
    if (!isolatedRoot().empty()) {
        std::filesystem::remove_all(isolatedRoot(), ec);
    }
}

void write(const std::filesystem::path& file, const char* contents) {
    g_mkdir_with_parents(file.parent_path().string().c_str(), 0700);
    g_file_set_contents(file.string().c_str(), contents, -1, nullptr);
}

/// The applications for links of this user, in the directories made above
void openLinksWithNothing() {
    write(isolatedRoot() / "data" / "applications" / "xopp-test-nothing.desktop",
          "[Desktop Entry]\nType=Application\nName=Nothing\nExec=true %u\nNoDisplay=true\n");
    write(isolatedRoot() / "config" / "mimeapps.list", "[Default Applications]\n"
                                                       "x-scheme-handler/http=xopp-test-nothing.desktop\n"
                                                       "x-scheme-handler/https=xopp-test-nothing.desktop\n"
                                                       "x-scheme-handler/mailto=xopp-test-nothing.desktop\n");
}

// Priority 101: run before the constructors of other translation units and libraries that might query the user
// directories (GLib caches them on first use).
__attribute__((constructor(101))) void isolateXdgDirectories() {
    g_setenv("GDK_DEBUG", "no-portals", FALSE);
    // Not with g_dir_make_tmp(): GLib asks for the temporary directory once, and would keep the shared one
    std::error_code ec;
    gchar* root = g_strdup((std::filesystem::temp_directory_path(ec) / "xournalpp-test-xdg-XXXXXX").string().c_str());
    if (ec || g_mkdtemp(root) == nullptr) {
        g_free(root);
        return;  // Keep the environment (e.g. set by ctest) rather than failing before main()
    }
    isolatedRoot() = root;

    const struct {
        const char* var;
        const char* sub;
    } dirs[] = {{"XDG_CONFIG_HOME", "config"},
                {"XDG_DATA_HOME", "data"},
                {"XDG_STATE_HOME", "state"},
                {"XDG_CACHE_HOME", "cache"},
                {"TMPDIR", "tmp"}};
    for (const auto& d: dirs) {
        gchar* path = g_build_filename(root, d.sub, nullptr);
        g_mkdir_with_parents(path, 0700);
        g_setenv(d.var, path, TRUE);
        g_free(path);
    }
    g_free(root);

    openLinksWithNothing();

    std::atexit(removeIsolatedRoot);
}

class ForgetLastTest final: public testing::EmptyTestEventListener {
    void OnTestStart(const testing::TestInfo&) override {
        std::error_code ec;
        if (isolatedRoot().empty()) {
            return;
        }
        for (const char* sub: {"config", "data", "state", "cache"}) {
            std::filesystem::remove_all(isolatedRoot() / sub / "xournalpp", ec);
        }
    }
};

[[maybe_unused]] const bool forgetsLastTest = [] {
    testing::UnitTest::GetInstance()->listeners().Append(new ForgetLastTest());  // which takes ownership
    return true;
}();

}  // namespace
