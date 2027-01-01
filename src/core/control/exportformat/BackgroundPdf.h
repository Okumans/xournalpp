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

#include <optional>  // for optional
#include <string>    // for string
#include <vector>    // for vector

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

/// A file the document was made of, which an export would replace
struct ExportSource {
    fs::path file;
    bool isOriginalPdf = false;  ///< The original of a PDF which the notebook holds inside
    bool readPartly = false;     ///< Not all of it is in the notebook
};

/**
 * The first of `targets` which is a file the document was made of: a picture, a template, a notebook which did not
 * become its file (Document::getReadFrom()) or the original of a PDF which it holds inside. An export may replace it,
 * after the user was told what would be lost; where nobody can be asked, it does not. Nothing if none is, or if
 * refusalToExport() refuses it anyway.
 */
std::optional<ExportSource> sourceAmong(const Document& doc, const std::vector<fs::path>& targets);

/// Why `source` is not replaced where nobody can be asked
std::string refusalToReplaceSource(const ExportSource& source);

/**
 * Whether the document may be exported to `file`: its folder is there and refusalToExport() has nothing against it.
 * Else errorMsg says why, if there is something to tell.
 */
bool testExportTarget(const Document& doc, const fs::path& file, std::string& errorMsg);

}  // namespace xoj::exporting
