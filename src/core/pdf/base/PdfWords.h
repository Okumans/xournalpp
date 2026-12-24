/*
 * Xournal++
 *
 * The words of a PDF page that a line is drawn under
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional

#include "util/Rectangle.h"  // for Rectangle

class Element;
class XojPdfPage;

namespace xoj::pdf {

/// The words of the PDF right above the element, if that is an underline (see ElementInteraction::underline). Nothing
/// if there is no text that stands on it: a line drawn by hand, or one that was moved away.
std::optional<xoj::util::Rectangle<double>> wordsAbove(const Element& e, XojPdfPage& page);

}  // namespace xoj::pdf
