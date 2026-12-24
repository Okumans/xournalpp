/*
 * Xournal++
 *
 * Where the linked words of a text are
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <vector>  // for vector

#include <pango/pango.h>  // for PangoLayout

#include "model/LinkTarget.h"  // for LinkTargetPtr
#include "util/Matrix.h"       // for Matrix
#include "util/Point.h"        // for Point

#include "LinkLook.h"  // for UnderlineLook

class Text;

namespace xoj::view {

/// Words that follow each other and lead to the same place
struct LinkedWords {
    LinkTargetPtr target;
    /// Exactly over the words, in page coordinates. Several for a link that is wrapped, or in text of mixed directions.
    std::vector<UnderlineLook::Line> lines;

    bool contains(const xoj::util::Point<double>& p) const;
};

/// The links on parts of the text of a layout (see TextLinkAttribute.h), in the order of the text
/// @param matrix takes the coordinates of the layout to the page
std::vector<LinkedWords> linkedWordsOf(const xoj::util::Matrix& matrix, PangoLayout* layout);
/// The same for a text laid out as TextView draws it. None while it is edited: the editor draws it then.
std::vector<LinkedWords> linkedWordsOf(const Text& text);

}  // namespace xoj::view
