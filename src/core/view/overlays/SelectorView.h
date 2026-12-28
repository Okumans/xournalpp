/*
 * Xournal++
 *
 * Displays the content of a selection
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */
#pragma once

#include "control/settings/CanvasColors.h"
#include "util/Color.h"
#include "util/DispatchPool.h"

#include "OverlayView.h"
#include "cairo.h"

class Selector;
class Range;

namespace xoj::view {
class Repaintable;

class SelectorView: public OverlayView, public xoj::util::Listener<SelectorView> {
public:
    SelectorView(const Selector* selector, Repaintable* parent, Color selectorColor);
    virtual ~SelectorView() noexcept;

    /**
     * @brief Draws the container to the given context
     */
    void draw(cairo_t* cr) const override;
    bool isViewOf(const OverlayBase* overlay) const override;
    /// Only the part of the page under the outline is composed again
    Range getOverlayBounds() const override;

    static constexpr struct FlagDirtyRegionRequest {
    } FLAG_DIRTY_REGION = {};
    void on(FlagDirtyRegionRequest, Range rg);

    static constexpr struct DeleteViewsRequest {
    } DELETE_VIEWS_REQUEST = {};
    void deleteOn(DeleteViewsRequest, Range rg);

private:
    const Selector* selector;
    Color selectorColor;

    static constexpr double BORDER_WIDTH_IN_PIXELS = 1;
    static constexpr double FILLING_OPACITY = CanvasColors::fillAlpha(CanvasRole::Selection);
};
};  // namespace xoj::view
