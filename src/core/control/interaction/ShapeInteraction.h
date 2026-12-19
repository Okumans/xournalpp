/*
 * Xournal++
 *
 * Select-tool behaviour of live shapes, split by kind: closed (rectangle, diamond, ellipse) and linear (line, arrow)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ElementInteraction.h"

namespace xoj::interaction {

/// Rectangle, diamond, ellipse. Classic hit rule for now.
class ClosedShapeInteraction final: public ElementInteraction {};

/// Line, arrow. Classic hit rule for now.
class LinearShapeInteraction final: public ElementInteraction {};

}  // namespace xoj::interaction
