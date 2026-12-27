/*
 * Xournal++
 *
 * What is behind the layers of a page
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <utility>  // for move

#include "util/Color.h"  // for Color
#include "util/Util.h"   // for npos

#include "BackgroundImage.h"  // for BackgroundImage
#include "PageType.h"         // for PageType

/// Paper, a page of the PDF or a picture, as one value: to ask for one, to give it to pages, to copy and to undo it
struct PageBackground {
    PageType type;
    size_t pdfPage = npos;       ///< of a PDF background
    BackgroundImage image{};     ///< of a picture. Copies share it
    Color color{Colors::white};  ///< of the paper. A PDF page or a picture covers it, but the page keeps it

    static PageBackground ofPdfPage(size_t pdfPage) { return {PageType(PageTypeFormat::Pdf), pdfPage}; }
    static PageBackground ofImage(BackgroundImage image) {
        return {PageType(PageTypeFormat::Image), npos, std::move(image)};
    }

    friend bool operator==(const PageBackground&, const PageBackground&) = default;
};
