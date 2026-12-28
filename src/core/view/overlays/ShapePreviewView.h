/*
 * Xournal++
 *
 * View of the shape being dragged out with the Shape tool
 *
 * @license GNU GPLv2 or later
 */
#pragma once

#include <cairo.h>  // for cairo_t

#include "util/DispatchPool.h"  // for Listener

#include "OverlayView.h"  // for ToolView

class ShapeToolHandler;
class OverlayBase;
class Range;

namespace xoj::view {
class Repaintable;

class ShapePreviewView final: public ToolView, public xoj::util::Listener<ShapePreviewView> {
public:
    ShapePreviewView(const ShapeToolHandler* handler, Repaintable* parent);
    ~ShapePreviewView() noexcept override;

    /// Draws the shape and any binding target highlights
    void draw(cairo_t* cr) const override;
    /// Draws only the shape (without binding highlights), for blitting to the page buffer
    void drawWithoutDrawingAids(cairo_t* cr) const override;
    [[nodiscard]] Range getDrawnRange() const override;
    [[nodiscard]] Range getOverlayBounds() const override;

    bool isViewOf(const OverlayBase* overlay) const override;

    static constexpr struct FlagDirtyRegionRequest {
    } FLAG_DIRTY_REGION = {};
    void on(FlagDirtyRegionRequest, const Range& rg);

    static constexpr struct FinalizationRequest {
    } FINALIZATION_REQUEST = {};
    /// Draws the preview to the page buffer and deletes this view
    void deleteOn(FinalizationRequest, const Range& rg);

private:
    const ShapeToolHandler* toolHandler;
};
}  // namespace xoj::view
