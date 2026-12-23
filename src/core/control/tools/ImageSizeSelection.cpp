#include "ImageSizeSelection.h"

#include "control/Control.h"                     // for Control
#include "control/settings/CanvasColors.h"       // for CanvasRole
#include "control/settings/Settings.h"           // for Settings
#include "gui/inputdevices/PositionInputData.h"  // for PositionInputData
#include "util/Rectangle.h"                      // for Rectangle

#include "ImageHandler.h"  // for ImageHandler

using namespace xoj::view;

ImageSizeSelection::ImageSizeSelection(Control* control, const PageRef& page):
        InputHandler(control, page), viewPool(std::make_shared<xoj::util::DispatchPool<ImageSizeSelectionView>>()) {}

void ImageSizeSelection::onButtonPressEvent(const PositionInputData& pos, double zoom) {
    this->startX = this->endX = pos.x / zoom;
    this->startY = this->endY = pos.y / zoom;
}

bool ImageSizeSelection::onMotionNotifyEvent(const PositionInputData& pos, double zoom) {
    updatePosition(pos.x / zoom, pos.y / zoom);
    return true;
}

void ImageSizeSelection::onButtonReleaseEvent(const PositionInputData&, double) {
    // size for image has been selected, now the image can be added
    ImageHandler imgHandler(control);
    imgHandler.insertImageWithSize(this->page, getSelectedSpace());
    finalize();
}

std::unique_ptr<xoj::view::OverlayView> ImageSizeSelection::createView(xoj::view::Repaintable* parent) const {
    return std::make_unique<ImageSizeSelectionView>(this, parent,
                                                    control->getSettings()->getCanvasColor(CanvasRole::Selection));
}

void ImageSizeSelection::updatePosition(double x, double y) {
    Range old(startX, startY);
    old.addPoint(endX, endY);
    old.addPoint(x, y);
    this->endX = x;
    this->endY = y;

    this->viewPool->dispatch(xoj::view::ImageSizeSelectionView::FLAG_DIRTY_REGION, old);
}

auto ImageSizeSelection::getSelectedSpace() const -> xoj::util::Rectangle<double> {
    const double width = this->startX < this->endX ? this->endX - this->startX : this->startX - this->endX;
    const double height = this->startY < this->endY ? this->endY - this->startY : this->startY - this->endY;
    const double x = this->startX < this->endX ? this->startX : this->endX;
    const double y = this->startY < this->endY ? this->startY : this->endY;
    return {x, y, width, height};
}

void ImageSizeSelection::finalize() {
    Range box(startX, startY);
    box.addPoint(endX, endY);
    this->viewPool->dispatchAndClear(xoj::view::ImageSizeSelectionView::FINALIZATION_REQUEST, box);
}
