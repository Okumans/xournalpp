/*
 * Xournal++
 *
 * Virtual class for showing overlays (e.g. active tools, selections and so on)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cairo.h>

#include "util/Range.h"

class OverlayBase;

namespace xoj::view {
class Repaintable;
class OverlayView {
public:
    OverlayView(Repaintable* parent): parent(parent) {}
    virtual ~OverlayView() = default;

    /**
     * @brief Draws the overlay to the given context
     */
    virtual void draw(cairo_t* cr) const = 0;

    virtual bool isViewOf(const OverlayBase* overlay) const = 0;

    /**
     * @brief Everything draw() may paint at this moment, in page coordinates, line widths and antialiasing included.
     * The canvas composites its overlay tiles only there, so what is painted outside is left on the screen or never
     * shown. An invalid Range means that it paints nothing.
     */
    [[nodiscard]] virtual Range getOverlayBounds() const = 0;

protected:
    Repaintable* parent;
};

class ToolView: public OverlayView {
public:
    ToolView(Repaintable* parent): OverlayView(parent) {}

    /**
     * @brief Draws without putative drawing aids (e.g. spline knots and tangents, text frame)
     */
    virtual void drawWithoutDrawingAids(cairo_t* cr) const { this->draw(cr); }

    /**
     * @brief The part of the page drawWithoutDrawingAids() has painted, in page coordinates, asked right after it.
     * It includes line widths, caps and antialiasing. An invalid Range means "not known": any part of the page.
     */
    [[nodiscard]] virtual Range getDrawnRange() const { return {}; }
};
};  // namespace xoj::view
