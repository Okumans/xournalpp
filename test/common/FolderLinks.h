/*
 * Xournal++
 *
 * Links for tests, to files and to folders
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <system_error>

#include "filesystem.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace xoj::test {

/// @return false if that is not possible here: on Windows not every user may do it
inline bool makeLink(const fs::path& target, const fs::path& link) {
    std::error_code ec;
#ifdef _WIN32
    // Not with std::filesystem: that of GCC cannot do it on Windows
    constexpr DWORD FOR_EVERYBODY = 0x2;  // In the developer mode of Windows
    const DWORD kind = fs::is_directory(target, ec) ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
    return CreateSymbolicLinkW(link.c_str(), target.c_str(), kind | FOR_EVERYBODY) ||
           CreateSymbolicLinkW(link.c_str(), target.c_str(), kind);
#else
    fs::create_symlink(target, link, ec);
    return !ec;
#endif
}

}  // namespace xoj::test
