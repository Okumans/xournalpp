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

#include "filesystem.h"  // for path

class Document;

namespace xoj::exporting {

/**
 * Whether writing to `target` would overwrite the file of the background PDF of the document. Also true for a PDF
 * attached to the document: the file it was read from may be the attachment itself (.xoj and old .xopp files).
 *
 * @throws fs::filesystem_error if the paths cannot be compared
 */
bool isBackgroundPdfFile(const Document& doc, const fs::path& target);

}  // namespace xoj::exporting
