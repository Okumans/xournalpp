/*
 * Xournal++
 *
 * What an export writes first, to take the target's place once it is complete
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "util/ReplacementSet.h"  // for ReplacementSet

#include "filesystem.h"  // for path

namespace xoj::exporting {

/**
 * A ReplacementSet of one file: an export writes to path() and calls commit() once everything is written. Until then
 * the target is untouched; without commit(), the temporary file is removed.
 */
class ReplacementFile {
public:
    /// Makes the temporary file. Check error(): a target which must not or cannot be written has none.
    explicit ReplacementFile(fs::path target);

    /// A message for the user, empty if path() can be written
    const std::string& error() const { return errorMessage; }
    const fs::path& path() const { return file; }
    bool isTarget() const { return file == target; }

    /// Puts path() in place of the target. @return A message for the user upon failure
    std::string commit();

private:
    xoj::util::ReplacementSet set;
    fs::path target;
    fs::path file;
    std::string errorMessage;
};

}  // namespace xoj::exporting
