/*
 * Xournal++
 *
 * A drag of a select tool: draws a box or a lasso and selects what is inside. A tap selects the element there.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr

#include "InputHandler.h"  // for InputHandler

class Selector;
class XojPageView;

class SelectAreaGesture: public InputHandler {
public:
    enum class Outline { BOX, LASSO };
    enum class Layers { ACTIVE, ALL };
    /// When what is found is added to the selection
    enum class Adds { WITH_SHIFT, ALWAYS };  ///< Shift counts at the release

    SelectAreaGesture(Control* control, const PageRef& page, XojPageView& view, Outline outline, Layers layers,
                      Adds adds = Adds::WITH_SHIFT);
    ~SelectAreaGesture() override;

    void onButtonPressEvent(const PositionInputData& pos, double zoom) override;
    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override;
    void onButtonReleaseEvent(const PositionInputData& pos, double zoom) override;
    void onSequenceCancelEvent() override {}  // Nothing was changed, and the page view removes the outline
    bool abandon() override { return true; }
    std::unique_ptr<xoj::view::OverlayView> createView(xoj::view::Repaintable* parent) const override;

    /// The area as it is drawn, nullptr before the press
    const Selector* getArea() const { return area.get(); }

private:
    XojPageView& view;
    const Outline outline;
    const Layers layers;
    const Adds adds;
    std::unique_ptr<Selector> area;
};
