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

/// Rectangle, diamond, ellipse. A click hits the stroke within a screen-pixel tolerance (or the area of a filled
/// shape). The empty inside of a hollow shape is an Interior hit for a double-click and nothing for a click.
class ClosedShapeInteraction final: public ElementInteraction {
public:
    Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const override;
};

/// Line, arrow. A click hits the body or a head within a screen-pixel tolerance.
class LinearShapeInteraction final: public ElementInteraction {
public:
    Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const override;
};

}  // namespace xoj::interaction
