#include "SelectAreaGesture.h"

#include "control/Control.h"                     // for Control
#include "control/settings/Settings.h"           // for Settings
#include "gui/inputdevices/PositionInputData.h"  // for PositionInputData
#include "util/Assert.h"                         // for xoj_assert
#include "view/overlays/SelectorView.h"          // for SelectorView

#include "SelectOnPage.h"  // for selectArea
#include "Selector.h"      // for RectangularSelector, LassoSelector

namespace {
/// The page view looks for the views of a gesture, the outline itself for those of the area
class AreaView: public xoj::view::SelectorView {
public:
    AreaView(const SelectAreaGesture* gesture, xoj::view::Repaintable* parent, Color color):
            SelectorView(gesture->getArea(), parent, color), gesture(gesture) {}

    bool isViewOf(const OverlayBase* overlay) const override {
        return overlay == gesture || SelectorView::isViewOf(overlay);
    }

private:
    const SelectAreaGesture* gesture;
};
}  // namespace

SelectAreaGesture::SelectAreaGesture(Control* control, const PageRef& page, XojPageView& view, Outline outline,
                                     Layers layers, Adds adds):
        InputHandler(control, page), view(view), outline(outline), layers(layers), adds(adds) {}

SelectAreaGesture::~SelectAreaGesture() = default;

void SelectAreaGesture::onButtonPressEvent(const PositionInputData& pos, double zoom) {
    const double x = pos.x / zoom;
    const double y = pos.y / zoom;
    const bool allLayers = this->layers == Layers::ALL;
    if (this->outline == Outline::LASSO) {
        this->area = std::make_unique<LassoSelector>(x, y, allLayers);
    } else {
        this->area = std::make_unique<RectangularSelector>(x, y, allLayers);
    }
}

bool SelectAreaGesture::onMotionNotifyEvent(const PositionInputData& pos, double zoom) {
    this->area->currentPos(pos.x / zoom, pos.y / zoom);
    return true;
}

void SelectAreaGesture::onButtonReleaseEvent(const PositionInputData& pos, double zoom) {
    xoj::select::selectArea(this->view, *this->area, pos.x / zoom, pos.y / zoom,
                            this->adds == Adds::ALWAYS || pos.isShiftDown());
}

auto SelectAreaGesture::createView(xoj::view::Repaintable* parent) const -> std::unique_ptr<xoj::view::OverlayView> {
    xoj_assert(this->area);
    return std::make_unique<AreaView>(this, parent,
                                      this->control->getSettings()->getCanvasColor(CanvasRole::Selection));
}
