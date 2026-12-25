/*
 * Xournal++
 *
 * What an export writes first, to take the target's place once it is complete
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "filesystem.h"  // for path

namespace xoj::exporting {

/**
 * An export writes to path(), a temporary file next to the target, and calls commit() once everything is written. Until
 * then the target is untouched; without commit(), the temporary file is removed.
 *
 * What is no regular file (a pipe, a terminal, /dev/stdout) cannot be replaced: path() is the target itself then, and
 * commit() does nothing.
 */
class ReplacementFile {
public:
    /// Makes the temporary file. Check error(): a target which must not or cannot be written has none.
    explicit ReplacementFile(fs::path target);
    ~ReplacementFile();
    ReplacementFile(ReplacementFile&& other) noexcept;
    ReplacementFile(const ReplacementFile&) = delete;
    ReplacementFile& operator=(const ReplacementFile&) = delete;
    ReplacementFile& operator=(ReplacementFile&&) = delete;

    /// A message for the user, empty if path() can be written
    const std::string& error() const { return errorMessage; }
    const fs::path& path() const { return file; }
    bool isTarget() const { return file == target; }

    /// Puts path() in place of the target (see Util::replaceFile). @return A message for the user upon failure
    std::string commit();

private:
    fs::path target;
    fs::path file;
    std::string errorMessage;
};

}  // namespace xoj::exporting
