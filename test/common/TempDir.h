/*
 * Xournal++
 *
 * A folder of a test's own, removed with everything in it when the test is over
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <stdexcept>
#include <system_error>

#include <glib.h>

#include "util/PathUtil.h"

#include "filesystem.h"

namespace xoj::test {

/// Tests read and write nothing in the current folder or in the sources: what one run leaves there, the next one reads
class TempDir {
public:
    TempDir() {
        GError* error = nullptr;
        char* made = g_dir_make_tmp("xournalpp-test-XXXXXX", &error);
        if (!made) {
            const std::string message = error->message;
            g_error_free(error);
            throw std::runtime_error(message);
        }
        folder = Util::fromGFilename(made);
        g_free(made);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(folder, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const fs::path& path() const { return folder; }
    fs::path operator/(const fs::path& name) const { return folder / name; }

private:
    fs::path folder;
};

/// Makes a folder the current one until the end of the test, for code that resolves relative paths
class CurrentPath {
public:
    explicit CurrentPath(const fs::path& folder): previous(fs::current_path()) { fs::current_path(folder); }
    ~CurrentPath() {
        std::error_code ec;
        fs::current_path(previous, ec);
    }
    CurrentPath(const CurrentPath&) = delete;
    CurrentPath& operator=(const CurrentPath&) = delete;

private:
    fs::path previous;
};

}  // namespace xoj::test
