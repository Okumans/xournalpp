/*
 * Xournal++
 *
 * Helper for reading / writing files
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstring>   // for strlen, size_t
#include <functional>  // for function
#include <optional>  // for optional
#include <string>
#include <string_view>  // for string, allocator, basic_string
#include <variant>   // for variant
#include <vector>    // for vector

#include <gio/gio.h>  // for GFile
#include <glib.h>     // for g_free, GError, g_error_free, g_filename_fro...

#include "util/StringUtils.h"
#include "util/raii/CStringWrapper.h"
#include "util/raii/GObjectSPtr.h"
#include "util/safe_casts.h"  // for as_signed

#include "filesystem.h"  // for path


namespace Util {
/**
 * Read a file to a string
 *
 * @param path Path to read
 * @param showErrorToUser Show an error to the user, if the file could not be read
 * @param openmode Mode to open the file
 *
 * @return contents if the file was read, std::nullopt if not
 */
[[maybe_unused]] [[nodiscard]] std::optional<std::string> readString(fs::path const& path, bool showErrorToUser = true,
                                                                     std::ios_base::openmode openmode = std::ios::in);

/**
 * Get escaped path, all " and \ are escaped
 */
[[maybe_unused]] [[nodiscard]] std::string getEscapedPath(const fs::path& path);

/**
 * @return true if this file has .xopp or .xoj extension
 */
[[maybe_unused]] [[nodiscard]] bool hasXournalFileExt(const fs::path& path);

/**
 * @return true if this file has a pdf extension
 */
[[nodiscard]] bool hasPdfFileExt(const fs::path& path);

/**
 * @return true if this file has a png extension
 */
[[nodiscard]] bool hasPngFileExt(const fs::path& path);

/**
 * Return true if the file has the extension of a page template (.xopt)
 */
[[nodiscard]] bool hasTemplateFileExt(const fs::path& path);

/**
 * Check if a path is absolute.
 *
 * Use this over fs::path::is_absolute to avoid a bug in libstdc++
 * regarding UNC paths on Windows.
 */
[[nodiscard]] bool isAbsolute(const fs::path& path);

/**
 * Clear the xournal extensions ignoring case (.xoj, .xopp)
 *
 * @param ext An extension to clear additionally, eg .pdf (would also clear
 *  .PDF.xopp etc.)
 */
void clearExtensions(fs::path& path, const std::string& ext = "");

// Uri must be ASCII-encoded!
[[maybe_unused]] [[nodiscard]] std::optional<fs::path> fromUri(const std::string& uri);

[[maybe_unused]] [[nodiscard]] std::optional<std::string> toUri(const fs::path& path);


[[maybe_unused]] [[nodiscard]] fs::path fromGFile(GFile* file);
[[maybe_unused]] [[nodiscard]] xoj::util::GObjectSPtr<GFile> toGFile(fs::path const& path);

/**
 * Stores a string in the encoding used by glib for filepaths
 * (see https://docs.gtk.org/glib/func.get_filename_charsets.html)
 */
class GFilename {
public:
    explicit GFilename(const fs::path& p);
    /// Assumes the string is in g_filename encoding. The string is NOT copied and is owned by the caller.
    explicit GFilename(const char* p);

    /// Assumes the string is in g_filename encoding. Takes ownership of the given string.
    [[nodiscard]] static GFilename assumeOwnerhip(char* p);

    [[nodiscard]] const char* c_str() const;

    [[nodiscard]] std::optional<fs::path> toPath() const;

private:
    GFilename() = default;

    /// We use a variant to minimize the number of copies of the string
    std::variant<const char*, xoj::util::OwnedCString, std::u8string> value;
};
[[maybe_unused]] [[nodiscard]] fs::path fromGFilename(const char* path);
[[maybe_unused]] [[nodiscard]] GFilename toGFilename(fs::path const& path);

/// The path as a text to show: valid UTF-8 whatever bytes the name consists of. Not for finding the file again.
[[nodiscard]] std::string toDisplayName(fs::path const& path);

[[maybe_unused]] [[nodiscard]] bool isChildOrEquivalent(fs::path const& path, fs::path const& base);

/// Moves the regular file `from` over `to`. On failure, returns false with both left as they were.
[[nodiscard]] bool safeRenameFile(fs::path const& from, fs::path const& to);

/// Makes sure that the content of a file (or the entries of a folder) is on the disk. False if it cannot be stored.
[[nodiscard]] bool syncToDisk(fs::path const& path);

/**
 * A file next to `file`, named `<prefix><name of file><suffix>`: a temporary file, a backup, an autosave.
 * Where the file system would refuse such a long name, the middle part is cut and gets a checksum of the whole name, so
 * that two files with long names do not share one. The result can be passed again.
 */
[[nodiscard]] fs::path siblingFile(fs::path const& file, std::string_view prefix, std::string_view suffix);

/// The file a chain of symbolic links leads to (which need not exist), or `path` itself
[[nodiscard]] fs::path followLinks(fs::path path);

/**
 * Puts the freshly written file `replacement` in place of `target`, in one rename: at every moment `target` holds its
 * previous or its new content. A symbolic link stays one, and the permissions of the previous file stay.
 * Meanwhile the previous content is also kept as `backup` (none if empty), which is deleted in the end unless
 * `retainBackup` is true.
 *
 * @return An empty string on success, else an error message for the user. After a failure `target` is unchanged and
 *         `replacement` is deleted.
 * @param rename How to move a file. Only tests pass another one.
 * @param retainBackup If true and `backup` is non-empty, keep `backup` on disk after a successful replacement.
 */
[[nodiscard]] std::string replaceFile(
        fs::path const& replacement, fs::path const& target, fs::path const& backup,
        const std::function<bool(fs::path const&, fs::path const&)>& rename = safeRenameFile,
        bool retainBackup = false);
[[maybe_unused]] void safeReplaceExtension(fs::path& p, const char* nexExtension);

[[maybe_unused]] fs::path ensureFolderExists(const fs::path& p);

enum class PathStorageMode { AS_ABSOLUTE_PATH, AS_RELATIVE_PATH };
/**
 * A Xournalpp file may include references to other PDF, PNG, etc. files on disk. This function converts an asset path
 * to a string destined for storage (e.g. in a .xopp file).
 *
 * If mode == ABSOLUTE, the path is made absolute before being converted to string
 * If mode == RELATIVE, this function assumes the .xopp file is in the directory `base` and it attempts to convert
 *      `assetPath` to a relative path, relative to `base`.
 *      If it is unable to create a relative path, it will return the path unchanged
 *
 * The result is a utf-8 string with '/' as directory delimiter
 */
[[nodiscard]] std::u8string normalizeAssetPath(const fs::path& assetPath, const fs::path& base, PathStorageMode mode);

/**
 * Convert to platform compatible path. Call this before
 * passing a path to another program.
 */
fs::path getLongPath(const fs::path& path);

[[deprecated("can produce invalid strings on windows, use fs::path::native()")]] [[nodiscard]]  //
auto system_single_byte_filename(const fs::path& path) -> std::string;

/**
 * Return the configuration folder path (may not be guaranteed to exist).
 */
[[maybe_unused]] [[nodiscard]] fs::path getConfigFolder();
[[maybe_unused]] [[nodiscard]] fs::path getConfigSubfolder(const fs::path& subfolder = "");
[[maybe_unused]] [[nodiscard]] fs::path getCacheSubfolder(const fs::path& subfolder = "");
[[maybe_unused]] [[nodiscard]] fs::path getDataSubfolder(const fs::path& subfolder = "");
[[maybe_unused]] [[nodiscard]] fs::path getStateSubfolder(const fs::path& subfolder = "");
[[maybe_unused]] [[nodiscard]] fs::path getConfigFile(const fs::path& relativeFileName = "");
[[maybe_unused]] [[nodiscard]] fs::path getConfigFileWithFallback(const fs::path& relativeFileName = "");
[[maybe_unused]] [[nodiscard]] fs::path getCacheFile(const fs::path& relativeFileName = "");
[[maybe_unused]] [[nodiscard]] fs::path getTmpDirSubfolder(const fs::path& subfolder = "");
[[maybe_unused]] [[nodiscard]] fs::path getAutosaveFilepath();
[[maybe_unused]] [[nodiscard]] fs::path getGettextFilepath(fs::path const& localeDir);
[[maybe_unused]] [[nodiscard]] fs::path getDataPath();
[[maybe_unused]] [[nodiscard]] fs::path getLocalePath();
[[maybe_unused]] [[nodiscard]] fs::path getExePath();  ///< folder containing the executable
/**
 * The folder which holds searchFile (e.g. "ui/main.ui"), looked for next to the executable, as in an installation
 * or a build tree. Empty if it is not found.
 */
[[nodiscard]] fs::path findResourcePath(const fs::path& searchFile);
fs::path getBuiltInPaletteDirectoryPath();
fs::path getCustomPaletteDirectoryPath();

/**
 * List all files in a directory sorted alphabetically
 *
 * If the directory does not exist it returns an empty list.
 * @param directory to search
 * @return files in directory
 */
std::vector<fs::path> listFilesSorted(fs::path directory);
}  // namespace Util
