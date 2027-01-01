/*
 * Xournal++
 *
 * A folder for the work of one job, which foreign files and programs may fill, and which goes away with its object
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>        // for atomic
#include <cstddef>       // for size_t
#include <cstdint>       // for uint64_t, int64_t
#include <memory>        // for unique_ptr
#include <optional>      // for optional
#include <string>        // for string
#include <string_view>   // for string_view
#include <system_error>  // for error_code
#include <vector>        // for vector

#include "util/FileLock.h"  // for FileLock

#include "filesystem.h"  // for path

namespace xoj::util {

/// Whether a file or a folder can have this name on Windows, and programs there can use it: without certain letters, a
/// dot or space at the end, and not that of a device, such as "nul" or "com1.txt". `part` has no folder in it
bool isNameOnWindows(std::string_view part);

/// A regular file which is open. Other programs may change, replace and delete it meanwhile
class OpenFile final {
public:
#ifdef _WIN32
    using Handle = void*;  // HANDLE
#else
    using Handle = int;
#endif
    /// Tells whether a file is still the one which was seen before, and as it was then. Another content of the same
    /// size which is written in place within one step of the clock of the file system is not noticed
    struct Stamp {
        std::uint64_t volume = 0;
        std::uint64_t index = 0;
        std::uint64_t size = 0;
        std::int64_t time = 0;
        bool operator==(const Stamp&) const = default;
    };

    /// A file for reading which the user has chosen: links are followed
    static std::optional<OpenFile> openChosen(const fs::path& path, std::error_code& error);

    explicit OpenFile(Handle handle): handle(handle) {}
    ~OpenFile();
    OpenFile(OpenFile&& other) noexcept;
    OpenFile& operator=(OpenFile&&) = delete;

    std::optional<Stamp> stamp() const;
    /// @return how many bytes were read, 0 at the end and after an error
    size_t read(std::uint64_t offset, char* to, size_t size, std::error_code& error) const;
    /// Adds to the end. errc::no_space_on_device if the disk is full or the user may not use more of it
    [[nodiscard]] std::error_code append(const char* data, size_t size) const;

private:
    friend class PrivateFolder;
    Handle handle;
};

/**
 * Names are relative to the folder, with '/' between the parts. What lies in the folder may come from an archive or a
 * program which somebody made to get at other files. So no link is followed, neither as the file nor as a folder on
 * the way, wherever it leads to, and a file which has a second name elsewhere (a hard link) is refused. That is not
 * asked about the name before, but ensured while opening and checked on what was opened. On Windows a name must be
 * written as the file is, capitals included: elsewhere the other name would be another file.
 *
 * A hard link is refused even if the other name is in the folder too: some archives have such files, and they count as
 * files which do not exist.
 *
 * What a program has mounted in the folder (a drive of the network, an archive, on Linux since 5.8 also another folder
 * of the same disk) is another place as well: it is not read, written, or listed, and nothing in it is deleted. The
 * folder stays then, until a start at which the mount is gone. A single file which is mounted is not told from others.
 * It is not deleted either, as the system does not do that, but it is read. Only an administrator can mount one.
 *
 * Each folder has a file "<name>.lock" beside it which its program holds, see removeLeftovers(). If the folders are on
 * a drive of the network whose locks count on one computer only (NFS with "local_lock"), a start on another computer
 * deletes what is in use. Where there are no locks at all, no folder is made, and none is deleted.
 *
 * It may be used from several threads. Its destructor deletes the folder, which takes a while if there is much in it.
 */
class PrivateFolder final {
public:
    /// Makes a new one, only for this user, in `parent`, which is made as well. It may not be a link: what somebody
    /// else keeps where it leads to could look like something of ours
    static std::unique_ptr<PrivateFolder> create(const fs::path& parent, std::error_code& error);
    /// Deletes the folders in `parent` whose program has ended without doing so: it was killed, or has crashed. This is
    /// done at every start. So what has not a name as create() gives it stays, and everything if `parent` is a link
    /// @param stop ends it early if it becomes true. The next start goes on
    static void removeLeftovers(const fs::path& parent, const std::atomic<bool>& stop);

    ~PrivateFolder();
    PrivateFolder(const PrivateFolder&) = delete;
    PrivateFolder& operator=(const PrivateFolder&) = delete;

    const fs::path& path() const { return folder; }
    /// For reading. errc::no_such_file_or_directory also for what is refused: who asks need not learn what is there
    std::optional<OpenFile> open(std::string_view name, std::error_code& error) const;
    /// For OpenFile::append(). Makes the file and the folders on the way
    std::optional<OpenFile> openForWriting(std::string_view name, std::error_code& error) const;
    /// The files in it and in the folders below, sorted, without those which open() refuses
    /// @param stop ends it early if it becomes true
    std::vector<std::string> list(const std::atomic<bool>& stop) const;

    /// The path of a file of that name, for other programs. Checks nothing
    fs::path pathOf(std::string_view name) const;

private:
    class Directory;
    PrivateFolder(fs::path folder, std::unique_ptr<Directory> root, FileLock lock);
    std::optional<OpenFile> openFile(std::string_view name, bool write, std::error_code& error) const;
    static bool remove(const Directory& parent, const fs::path& name, const std::atomic<bool>& stop);

    fs::path folder;
    std::unique_ptr<Directory> root;  ///< Open: nobody can put another one in its place
    FileLock lock;
};
}  // namespace xoj::util
