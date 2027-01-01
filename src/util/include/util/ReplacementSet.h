/*
 * Xournal++
 *
 * Writes files which take the place of others together: all of them, or none
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <cstdint>     // for uintmax_t
#include <functional>  // for function
#include <optional>    // for optional
#include <string>      // for string
#include <vector>      // for vector

#include "filesystem.h"  // for path

namespace xoj::util {

/**
 * Each target gets a temporary file next to it (add()), which is written by the caller. commit() then puts all of them
 * into place, in the order of add(): the main file of a set goes last. Until then the targets are untouched, and
 * without commit() the temporary files are removed.
 *
 * A replacement which is reported as failed counts as done only if the name certainly leads to the new file (a network
 * folder may report what did not happen). Otherwise it is a failure. A new file is only removed when going back if it
 * is certainly the one which was put there; one which another program has written into since, without changing its
 * size, within the same step of the clock, cannot be told apart.
 *
 * If one replacement fails, the files which were replaced already get their old content back, and those which were not
 * there before are removed. For this, what a target held is kept as "<name>.previous-<six letters>" until all are in
 * place (a hard link, or where the file system has none a copy, which has the content and the date but not the extended
 * attributes). A file of that name is whole from the first moment. If even going back fails, these files stay and the
 * message names them; nothing ever removes what could be somebody's last copy. A power cut in the middle of commit()
 * can leave new files beside old ones, never a broken one.
 *
 * A symbolic link stays one: the file it leads to is replaced. A read-only file is not replaced.
 *
 * What is no regular file (a pipe, a terminal, /dev/stdout) cannot be replaced: its path() is the target itself, and
 * commit() leaves it alone.
 */
class ReplacementSet {
public:
    /// Which file a name leads to: device and inode, on Windows the volume and the file index
    struct FileId {
        std::uint64_t volume;
        std::uint64_t index;
        bool operator==(const FileId&) const = default;
    };

    /// What is done to the file system, for tests to stand in for what cannot be had there
    struct Operations {
        /// Moves a file over another one, like Util::safeRenameFile
        std::function<bool(const fs::path& from, const fs::path& to)> rename;
        /// A second name for a file. False where the file system has no hard links
        std::function<bool(const fs::path& file, const fs::path& name)> hardLink;
        /// See Util::syncToDisk
        std::function<bool(const fs::path& file)> sync;
        /// Removes a file; also true if there is none
        std::function<bool(const fs::path& file)> remove;
        /// Whether another program holds the file open so that it cannot be replaced: on Windows only
        std::function<bool(const fs::path& file)> openElsewhere;
        /// Nothing if the file system does not tell
        std::function<std::optional<FileId>(const fs::path& file)> identify;

        static Operations standard();
    };

    explicit ReplacementSet(Operations operations = Operations::standard());
    ~ReplacementSet();
    ReplacementSet(ReplacementSet&& other) noexcept = default;
    ReplacementSet(const ReplacementSet&) = delete;
    ReplacementSet& operator=(const ReplacementSet&) = delete;
    ReplacementSet& operator=(ReplacementSet&&) = delete;

    /**
     * Makes the temporary file for `target`.
     * @return A message for the user if the target must not or cannot be written: it is not part of the set then
     */
    [[nodiscard]] std::string add(const fs::path& target);
    /// Takes the last added target out again, with its temporary file
    void removeLast();
    /// Where the content of the target added last is written
    const fs::path& lastPath() const { return entries.back().temp; }

    /// @return A message for the user upon failure. The set is empty afterwards either way
    [[nodiscard]] std::string commit();

    /// What the user reads if `target` cannot be replaced because another program holds it open
    static std::string openElsewhereMessage(const fs::path& target);

private:
    /**
     * What tells a written file from another one, without reading it: a rename keeps all three. Size and time alone do
     * not: an old and a new file can easily have the same, as clocks of file systems step in up to 2 seconds.
     */
    struct Stamp {
        std::optional<FileId> id;
        fs::file_time_type time;
        std::uintmax_t size;
        bool operator==(const Stamp&) const = default;
        bool looksLike(const Stamp& other) const { return time == other.time && size == other.size; }
    };
    std::optional<Stamp> stampOf(const fs::path& file) const;

    struct Entry {
        fs::path target;
        fs::path temp;                 ///< The target itself if it cannot be replaced; empty once it is moved
        fs::path kept;                 ///< What the target held before, while others are replaced
        bool existed = false;          ///< Right before it was replaced
        std::optional<Stamp> before;   ///< Of what was there then
        std::optional<Stamp> written;  ///< Of what was put there
        bool uncertain = false;        ///< Its replacement failed, and what is there now may not be the old file
    };

    std::string replaceAll();
    std::string couldNotKeep(const fs::path& target) const;
    /// Whether the name certainly leads to the file with this stamp
    bool isFile(const fs::path& file, const std::optional<Stamp>& stamp) const;
    /// Whether what is there is neither the old file nor what was to take its place
    bool isForeign(const Entry& entry, const fs::path& file) const;
    /// Puts back what the first `count` entries held. @return What the user has to know if that fails
    std::string goBack(size_t count);
    fs::path keep(const fs::path& file) const;
    void discard();

    Operations operations;
    std::vector<Entry> entries;
};

}  // namespace xoj::util
