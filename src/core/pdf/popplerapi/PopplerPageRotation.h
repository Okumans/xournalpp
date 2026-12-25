/*
 * Xournal++
 *
 * The rotation of the pages of a PDF, which Poppler's GLib interface does not tell
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <memory>   // for shared_ptr
#include <string>   // for string

#include <poppler.h>  // for PopplerDocument

#include "filesystem.h"  // for path

/// The callers hold the mutex of the document
namespace xoj::popplerapi {

/// Notes on a freshly loaded document what it was read from: these bytes, or without them this file
void rememberPdfSource(PopplerDocument* document, std::shared_ptr<const std::string> bytes, fs::path file,
                       std::string password);

/**
 * @return by how many degrees the page is turned clockwise for showing it: 0, 90, 180 or 270. The first call reads the
 * PDF with qpdf. 0 if that fails, or in a build without qpdf.
 */
int pageRotation(PopplerDocument* document, size_t page);

}  // namespace xoj::popplerapi
