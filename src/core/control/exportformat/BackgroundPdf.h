/*
 * Xournal++
 *
 * Protection of the files of a document (itself, its background PDF and pictures, what it was made from) against being
 * written over
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "filesystem.h"  // for path

class Document;

namespace xoj::exporting {

/**
 * Whether writing to `target` would destroy something that the document shows, see Document::getNeededFiles(). To call
 * before a file of the document is written: by every writer (a save as well as an export), for every file.
 * @return Why `target` must not be written (a message for the user), empty if it may be
 */
std::string refusalToWrite(const Document& doc, const fs::path& target);

/// As refusalToWrite(), for an export: it must not replace the notebook's own file either. A save does that.
std::string refusalToExport(const Document& doc, const fs::path& target);

/**
 * The first of `targets` which is the file the document was made from: a picture or template, or the original of a PDF
 * which the notebook holds inside. An export may replace it, after the user was told what would be lost. Empty if none
 * is, or if refusalToExport() refuses it anyway.
 */
fs::path sourceAmong(const Document& doc, const std::vector<fs::path>& targets);

}  // namespace xoj::exporting
