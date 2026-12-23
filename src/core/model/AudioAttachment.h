/*
 * Xournal++
 *
 * A recording stored inside a notebook
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for shared_ptr, enable_shared_from_this
#include <string>  // for string

#include "filesystem.h"  // for path

/**
 * A recording that came inside a notebook and stays with it, as opposed to one in the user's audio folder. The elements
 * it belongs to share it. The bytes are held in memory: they outlive the archive they were read from, and any temporary
 * copy of them.
 */
class AudioAttachment: public std::enable_shared_from_this<AudioAttachment> {
    struct Private {};  ///< Only create() and fromFile() construct: always in a shared_ptr

public:
    AudioAttachment(Private, fs::path name, std::string data);

    static std::shared_ptr<const AudioAttachment> create(fs::path name, std::string data);
    /// The attachment `name` whose copy is `file` (see getFile()), or nullptr if that cannot be read
    static std::shared_ptr<const AudioAttachment> fromFile(const fs::path& name, const fs::path& file);

    /// The name it had inside the notebook, e.g. "attachments/rec.ogg"
    const fs::path& getName() const { return name; }
    const std::string& getData() const { return data; }
    /// A temporary file holding the recording, for players. Written when first needed. Empty upon failure.
    fs::path getFile() const;

private:
    fs::path name;
    std::string data;
    mutable fs::path file;
};
