/*
 * Xournal++
 *
 * Protection of the files which a document needs (its background PDF and pictures) against being written over
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "filesystem.h"  // for path

class Document;

namespace xoj::exporting {

/**
 * Whether writing to `target` would destroy something that the document shows, see Document::getNeededFiles(). To call
 * before a file of the document is written: by every writer (a save as well as an export), for every file.
 * @return Why `target` must not be written (a message for the user), empty if it may be
 */
std::string refusalToWrite(const Document& doc, const fs::path& target);

}  // namespace xoj::exporting
