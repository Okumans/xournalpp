/*
 * Xournal++
 *
 * Protection of the background PDF against exports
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
 * Whether writing to `target` would destroy the PDF that a notebook shows as its background: a linked PDF, or the file
 * in which .xoj and old .xopp notebooks keep an attached one. The original of a PDF that the notebook embeds is not
 * needed any more, and may be replaced.
 *
 * @throws fs::filesystem_error if the paths cannot be compared
 */
bool isNeededBackgroundPdf(const Document& doc, const fs::path& target);

/**
 * To call before a file of the document is written: by every writer, for every file.
 * @return Why `target` must not be written (a message for the user), empty if it may be
 */
std::string refusalToWrite(const Document& doc, const fs::path& target);

}  // namespace xoj::exporting
