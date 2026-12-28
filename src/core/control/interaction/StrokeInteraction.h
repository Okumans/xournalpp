/*
 * Xournal++
 *
 * Select-tool behaviour of strokes
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ElementInteraction.h"

namespace xoj::interaction {

/// Classic hit rule (CLASSIC_PICK_RADIUS, CLASSIC_ACTIVATE_RADIUS); a double-click does nothing.
class StrokeInteraction final: public ElementInteraction {
public:
    std::unique_ptr<xoj::view::LinkLook> linkLook(const Element& e) const override;
    std::optional<Underline> underline(const Element& e) const override;
    EraserEffect eraserEffect(const Element&) const override { return EraserEffect::Cut; }
    bool eraserTouches(const Element& e, double x, double y, double halfSize) const override;
};

}  // namespace xoj::interaction
