#include "SearchResultView.h"

#include "control/SearchControl.h"
#include "control/settings/Settings.h"
#include "util/Range.h"
#include "util/raii/CairoWrappers.h"
#include "view/Repaintable.h"

using namespace xoj::view;

SearchResultView::SearchResultView(const SearchControl* searchControl, Repaintable* parent, const Settings* settings):
        OverlayView(parent), searchControl(searchControl), settings(settings) {
    this->registerToPool(searchControl->getViewPool());
}

SearchResultView::~SearchResultView() noexcept { this->unregisterFromPool(); }

void SearchResultView::draw(cairo_t* cr) const {
    const XojPdfRectangle* highlightRect = this->searchControl->getHighlightRect();
    xoj::util::CairoSaveGuard saveGuard(cr);

    cairo_set_line_width(cr, BORDER_WIDTH_IN_PIXELS / this->parent->getZoom());

    for (const XojPdfRectangle& rect: this->searchControl->getResults()) {
        cairo_rectangle(cr, rect.x1, rect.y1, rect.x2 - rect.x1, rect.y2 - rect.y1);
        const bool active = &rect == highlightRect;
        const CanvasRole role = active ? CanvasRole::SearchHitActive : CanvasRole::SearchHit;
        const Color color = settings->getCanvasColor(role);
        Util::cairo_set_source_rgbi(cr, color);
        cairo_stroke_preserve(cr);
        Util::cairo_set_source_rgbi(cr, color, CanvasColors::fillAlpha(role));
        cairo_fill(cr);
    }
}

Range SearchResultView::getOverlayBounds() const {
    Range rg;
    for (const XojPdfRectangle& rect: this->searchControl->getResults()) {
        rg.addPoint(rect.x1, rect.y1);
        rg.addPoint(rect.x2, rect.y2);
    }
    rg.addPadding(BORDER_WIDTH_IN_PIXELS / this->parent->getZoom());
    return rg;
}

bool SearchResultView::isViewOf(const OverlayBase* overlay) const { return overlay == this->searchControl; }

void SearchResultView::on(SearchResultView::SearchChangedNotification) {
    Range rg = this->parent->getVisiblePart();
    if (!rg.empty()) {
        this->parent->flagDirtyRegion(this->parent->getVisiblePart());
    }
}
