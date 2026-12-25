/*
 * Xournal++
 *
 * Which autosave file a running program has written, so that a later start finds it if the program was killed
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "util/FileLock.h"  // for FileLock

#include "filesystem.h"  // for path

/**
 * A pair of files in the state folder: `<id>.ini` names the autosave, `<id>.lock` is locked as long as the program runs
 * which wrote it (or the one which is asking the user about it). A record whose lock is free was left behind.
 *
 * Nothing is on disk as long as there is no autosave, and after a normal end.
 */
class AutosaveRecord final {
public:
    struct Work {
        fs::path autosave;
        fs::path document;  ///< Empty if the document has never been saved
        bool operator==(const Work&) const = default;
    };

    /// An empty record of this process
    explicit AutosaveRecord(fs::path folder);

    /// The readable records which no running program holds. They are held by the caller then, until they are destroyed.
    static std::vector<AutosaveRecord> claimLeftovers(const fs::path& folder);

    /**
     * Records `work` instead of what was recorded before. It is safely on disk afterwards.
     * @return false if that failed: getWork() is `work` nevertheless, but no other program will find it
     */
    bool write(Work work);
    /// Forgets what was recorded. The autosave file stays.
    void clear();

    const std::optional<Work>& getWork() const { return work; }
    /// Whether another program would find it
    bool isStored() const { return lock.has_value(); }
    /// No two records have the same one. Empty as long as nothing is stored.
    const std::string& getId() const { return id; }

    /**
     * The crash handler notes here the id of the record of the document in the emergency save, as an autosave of the
     * same document is no other work.
     */
    static fs::path emergencySaveNote(const fs::path& folder);

private:
    fs::path file() const;

    fs::path folder;
    std::string id;
    std::optional<FileLock> lock;
    std::optional<Work> work;
};
