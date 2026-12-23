/*
 * Xournal++
 *
 * Select a size before inserting an image
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "util/DispatchPool.h"                     // for Listener
#include "util/Rectangle.h"                        // for Rectangle
#include "view/overlays/ImageSizeSelectionView.h"  // for ImageSizeSelectionView

#include "InputHandler.h"  // for InputHandler

using namespace xoj::view;

/// A drag of the Image tool: the space the chosen image is put into
class ImageSizeSelection: public InputHandler {
public:
    ImageSizeSelection(Control* control, const PageRef& page);

    void onButtonPressEvent(const PositionInputData& pos, double zoom) override;
    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override;
    void onButtonReleaseEvent(const PositionInputData& pos, double zoom) override;
    void onSequenceCancelEvent() override { finalize(); }
    std::unique_ptr<xoj::view::OverlayView> createView(xoj::view::Repaintable* parent) const override;

    auto getSelectedSpace() const -> xoj::util::Rectangle<double>;

    inline auto getViewPool() const -> const std::shared_ptr<xoj::util::DispatchPool<ImageSizeSelectionView>>& {
        return viewPool;
    }

private:
    void updatePosition(double x, double y);
    void finalize();

    double startX = 0;
    double startY = 0;
    double endX = 0;
    double endY = 0;

    std::shared_ptr<xoj::util::DispatchPool<ImageSizeSelectionView>> viewPool;
};
