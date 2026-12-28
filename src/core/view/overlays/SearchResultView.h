/*
 * Xournal++
 *
 * View highlighting search results
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */
#pragma once

#include <cairo.h>  // for cairo_t

#include "control/settings/CanvasColors.h"
#include "util/Color.h"
#include "util/DispatchPool.h"  // for Listener
#include "view/overlays/OverlayView.h"

class OverlayBase;
class SearchControl;
class Settings;

namespace xoj::view {
class Repaintable;

class SearchResultView final: public OverlayView, public xoj::util::Listener<SearchResultView> {

public:
    SearchResultView(const SearchControl* searchControl, Repaintable* parent, const Settings* settings);
    ~SearchResultView() noexcept override;

    /**
     * @brief Draws the overlay to the given context
     */
    void draw(cairo_t* cr) const override;

    bool isViewOf(const OverlayBase* overlay) const override;
    Range getOverlayBounds() const override;

    /**
     * Listener interface
     */
    static constexpr struct SearchChangedNotification {
    } SEARCH_CHANGED_NOTIFICATION = {};
    void on(SearchChangedNotification);

private:
    const SearchControl* searchControl;
    const Settings* settings;  ///< read at draw time: the colors follow the theme and the system accent

public:
    // Width of the line delimiting moved elements
    static constexpr int BORDER_WIDTH_IN_PIXELS = 1;
    // Opacity of the background
    static constexpr double BACKGROUND_OPACITY = CanvasColors::fillAlpha(CanvasRole::SearchHit);
};
};  // namespace xoj::view
