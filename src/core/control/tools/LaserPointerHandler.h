/*
 * Xournal++
 *
 * Handles a laser pointer that draws temporary strokes
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>
#include <memory>  // for unique_ptr

#include "model/PageRef.h"  // for PageRef
#include "util/raii/GSourceURef.h"

#include "InputHandler.h"  // for InputHandler

class Control;
class PositionInputData;
class TemporaryStrokeHandler;
class XojPageView;

namespace xoj::util {
template <class T>
class DispatchPool;
};


namespace xoj::view {
class OverlayView;
class Repaintable;
class LaserPointerView;
};  // namespace xoj::view

class LaserPointerHandler: public InputHandler {
public:
    LaserPointerHandler(XojPageView* pageView, Control* control, const PageRef& page);
    ~LaserPointerHandler() override;

    void onSequenceCancelEvent() override;
    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override;
    void onButtonReleaseEvent(const PositionInputData& pos, double zoom) override;
    void onButtonPressEvent(const PositionInputData& pos, double zoom) override;
    void onButtonDoublePressEvent(const PositionInputData&, double) override {}
    bool onKeyPressEvent(const KeyEvent&) override { return false; }
    bool onKeyReleaseEvent(const KeyEvent&) override { return false; }

    std::unique_ptr<xoj::view::OverlayView> createView(xoj::view::Repaintable* parent) const override;

    /// Once a stroke is finished, it stays until it has faded
    Persistence persistence() const override { return hasFinishedStrokes ? Persistence::LINGERING : Persistence::NONE; }

    inline auto getViewPool() const -> std::shared_ptr<xoj::util::DispatchPool<xoj::view::LaserPointerView>> {
        return viewPool;
    }

private:
    static void triggerFadeoutCallback(LaserPointerHandler* self);
    static gboolean fadeoutCallback(LaserPointerHandler* self);

private:
    std::unique_ptr<TemporaryStrokeHandler> strokehandler;
    std::shared_ptr<xoj::util::DispatchPool<xoj::view::LaserPointerView>> viewPool;

    XojPageView* pageView;

    xoj::util::GSourceURef fadeoutTimer;
    uint8_t fadeoutAlpha = 255;
    const unsigned int fadeoutStartDelay;
    bool hasFinishedStrokes;
};
