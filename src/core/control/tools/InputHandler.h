/*
 * Xournal++
 *
 * Handles input and optimizes the stroke
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr

#include <gdk/gdk.h>  // for GdkEventKey

#include "model/OverlayBase.h"
#include "model/PageRef.h"  // for PageRef

class Control;
class Point;
class Stroke;
class PositionInputData;
struct KeyEvent;

namespace xoj::view {
class OverlayView;
class Repaintable;
};  // namespace xoj::view

/**
 * @brief A base class to handle pointer input
 *
 * The InputHandler receives various events from a XojPageView
 * and updates the XojPageView to display strokes being
 * drawn
 *
 * The page view keeps the gesture until its own call has returned: it may choose another tool or change the selection
 * from inside an event. That can cancel it, but not delete it.
 */
class InputHandler: public OverlayBase {
public:
    InputHandler(Control* control, const PageRef& page);
    virtual ~InputHandler();

public:
    /**
     * This method is called from the XojPageView as soon
     * as the pointer is moved while this InputHandler
     * is active. It is used to update internal data
     * structures and queue repaints of the XojPageView
     * if necessary
     */
    virtual bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) = 0;

    /**
     * This method is called from the XojPageView when a keypress is detected.
     * It is used to update internal data structures and queue
     * repaints of the XojPageView if necessary.
     */
    virtual bool onKeyPressEvent(const KeyEvent&) { return false; }
    virtual bool onKeyReleaseEvent(const KeyEvent&) { return false; }

    /**
     * The current input device for stroken, do not react on other devices (linke mices)
     * This method is called from the XojPageView as soon
     * as the pointer is released.
     */
    virtual void onButtonReleaseEvent(const PositionInputData& pos, double zoom) = 0;

    /**
     * This method is called from the XojPageView as soon
     * as the pointer is pressed.
     */
    virtual void onButtonPressEvent(const PositionInputData& pos, double zoom) = 0;

    /**
     * This method is called from the XojPageView as soon
     * as the pointer is pressed a second time.
     */
    virtual void onButtonDoublePressEvent(const PositionInputData&, double) {}
    /// The pointer is pressed a third time
    virtual void onButtonTriplePressEvent(const PositionInputData&, double) {}

    /**
     * Asked after a press and a motion: the gesture has done its work although the button is still down. The page view
     * drops it at once; it gets neither the release nor a cancel. The rest of the input sequence does nothing.
     */
    virtual bool isFinished() const { return false; }

    /**
     * Asked after a motion: the gesture which goes on instead, once this one knows what the user is doing. The page
     * view drops this one, which gets neither the release nor a cancel, and gives the new one the press this one got,
     * and then the motion. nullptr: this one goes on.
     */
    virtual std::unique_ptr<InputHandler> successor() { return nullptr; }

    /**
     * This method is called when an action taken by the pointer is canceled.
     * It is used, for instance, to cancel a stroke drawn when a user starts
     * to zoom on a touchscreen device.
     */
    virtual void onSequenceCancelEvent() = 0;

    /**
     * The preview of the gesture, or nullptr if it draws none. Asked once, after the press. The page view removes it
     * together with the gesture (OverlayView::isViewOf).
     */
    virtual std::unique_ptr<xoj::view::OverlayView> createView(xoj::view::Repaintable* parent) const;

    /// What becomes of a gesture once its input sequence is over (released or cancelled)
    enum class Persistence {
        NONE,      ///< it is dropped
        EDITING,   ///< it goes on and takes the next input (spline)
        LINGERING  ///< it is finished but still visible: the next press of its tool uses it again (laser pointer)
    };
    virtual Persistence persistence() const { return Persistence::NONE; }

    /// The tool changes while the gesture is running: end it, keeping what a user would expect to keep
    virtual void interrupt() { onSequenceCancelEvent(); }

    /// The gesture holds elements of the document: it has to end before anything else edits the document
    virtual bool holdsElements() const { return false; }

    /**
     * The page view goes away while the gesture is running
     * @return true if the gesture took back its changes and is to be dropped now
     */
    virtual bool abandon() { return false; }

    Stroke* getStroke() const;

protected:
    [[nodiscard]] static std::unique_ptr<Stroke> createStroke(Control* control);

    static bool validMotion(Point p, Point q);

    /**
     * Smaller movements will be ignored.
     * Expressed in page coordinates
     */
    static constexpr double PIXEL_MOTION_THRESHOLD = 0.3;

protected:
    Control* control;
    PageRef page;

    std::unique_ptr<Stroke> stroke;
};
