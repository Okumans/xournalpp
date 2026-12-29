/*
 * Xournal++
 *
 * [Header description]
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <limits>    // for numeric_limits
#include <optional>  // for optional

#include "control/tools/CursorSelectionType.h"  // for CursorSelectionType
#include "gui/inputdevices/InputEvents.h"  // for InputEvent
#include "util/Point.h"
#include "util/raii/AliveFlag.h"
#include "util/raii/GSourceURef.h"

#include "AbstractInputHandler.h"  // for AbstractInputHandler

class EditSelection;
class InputContext;
class PositionInputData;
class XojPageView;

enum class PressureMode { NO_PRESSURE, DEVICE_PRESSURE, INFERRED_PRESSURE };

class PenInputHandler: public AbstractInputHandler {
protected:
    /**
     * Whether the current device class has a device with button 1 in pressed state
     */
    bool deviceClassPressed = false;
    /**
     * modifier variables storing whether button 2, 3, 4, and 5 are pressed
     */
    bool modifier2 = false;
    bool modifier3 = false;
    bool modifier4 = false;
    bool modifier5 = false;

    /**
     * Reference to the last event
     */
    InputEvent lastEvent{};

    /// A press which has taken hold of the selection: what it does if it is a click, and what if it is a drag
    struct SelectionPress {
        /// Ends the drag which the press has started, in its own way
        using Click = void (PenInputHandler::*)(EditSelection& selection, const InputEvent& release);

        xoj::util::Point<double> absolute;  ///< to tell a drag from a click
        xoj::util::Point<double> onPage;    ///< where a drag is taken up again, with the copy
        Click click = nullptr;              ///< nullptr: a click is a drag which goes nowhere
        bool dragsCopy = false;             ///< a copy is taken along once it is a drag, and not before
        guint32 start = 0;
        guint32 clickTime = std::numeric_limits<guint32>::max();  ///< in ms; a longer press is a drag, however short

        /// Whether it is still a click if the pointer is there now
        bool isClickAt(const InputEvent& event) const;
    };
    std::optional<SelectionPress> selectionPress;

    PressureMode pressureMode{PressureMode::NO_PRESSURE};

    /**
     * Last pressure measured or inferred.
     */
    double lastPressure{0.0};

    /**
     * Reference to the last event actually hitting a page
     */
    InputEvent lastHitEvent{};

    /**
     * Start position to reference scroll offset
     */
    xoj::util::Point<double> scrollStartPosition{0., 0.};

    /**
     * The scroll offset vector
     */
    xoj::util::Point<double> scrollOffsetVector{0., 0.};

    /**
     * Whether the current input sequence started outside of a page area (e.g. on the margins between or beside
     * pages). Such input sequences act as if the hand tool were selected: dragging scrolls the view, independent
     * of the currently active tool.
     */
    bool inputStartedOutsidePageArea = false;
    bool temporaryPan = false;

    /**
     * Flag whether pen is within the widget
     */
    bool penInWidget = false;

    /**
     * Page a selection started at as we require this for motion updates
     */
    XojPageView* sequenceStartPage = nullptr;

    /**
     * For tap event filtering. See Preferences->Drawing Area->Action on Tool Tap
     */
    guint32 lastActionEndTimeStamp = 0U;
    guint32 lastActionStartTimeStamp = 0U;
    xoj::util::Point<double> sequenceStartPosition;

    xoj::util::GSourceURef leaveScrollTimer;
    xoj::util::Point<int> leaveScrollOffset{0, 0};
    bool scrollDispatchPending = false;
    xoj::util::AliveFlag aliveFlag;

public:
    explicit PenInputHandler(InputContext* inputContext);
    ~PenInputHandler() override;

    bool isActiveFreehandStroke() const;
    /// From a press until its release or cancellation, whatever the tool does with it
    bool hasActiveSequence() const;
    void cancelActiveInput();
    /// If the running sequence holds this view, ends it: nothing happens anymore until the next press
    void onPageViewRemoved(const XojPageView* view);
    bool hasLeaveScrollTimerForTest() const { return static_cast<bool>(leaveScrollTimer); }

protected:
    /// What this press on the inside of the selection is to do, by the buttons and keys which are held
    SelectionPress pressOnSelection(const InputEvent& event, const PositionInputData& pos,
                                    CursorSelectionType type) const;
    /// Ctrl+click: follows a link, also the one of an object that is selected
    void followLinkInSelection(EditSelection& selection, const InputEvent& release);
    /// Shift+click: adds what is under the pointer and not selected
    void addToSelection(EditSelection& selection, const InputEvent& release);

    /// A click with nothing held: the object there is the one which the others are lined up with, or no longer
    void chooseInSelection(EditSelection& selection, const InputEvent& release);

    /// The running sequence has just been ended by the removal of its page view
    virtual void onSequenceAbandoned() {}

    /**
     * Action for the start of an input
     * @param event The event triggering the action
     */
    bool actionStart(InputEvent const& event);

    /**
     * Action for motion during an input
     * @param event The event triggering the action
     */
    bool actionMotion(InputEvent const& event);

    /**
     * Action for a discrete input.
     */
    void actionPerform(InputEvent const& event);

    void actionLeaveWindow(InputEvent const& event);
    void actionEnterWindow(InputEvent const& event);

    /**
     * Action for the end of an input
     * @param event The event triggering the action
     */
    bool actionEnd(InputEvent const& event);

    /**
     * @brief Change the tool according to the InputHandler and buttons pressed
     *
     * @param event some Inputevent
     * @return true if tool was changed successfully
     * @return false if tool was not changed successfully (currently only in TouchDrawingInputHandler)
     */
    virtual bool changeTool(InputEvent const& event) = 0;

    /**
     * Do the scrolling with the hand tool
     */
    void handleScrollEvent(InputEvent const& event);

    /**
     * Stores references to the provided event in lastEvent and lastHitEvent
     * Use this to update the references for the last event.
     * lastHitEvent will only be updated when the event did hit a page
     * @param event
     */
    void updateLastEvent(InputEvent const& event);
    void updateLastEvent(InputEvent const& event, XojPageView* currentPage);

    /**
     * Estimate pressure based on pen speed using the previous event.
     *
     * @param pos The position of the current event
     * @param page The page the event is relative to.
     * @return The filtered pressure.
     */
    double inferPressureValue(PositionInputData const& pos, XojPageView* page);

    /**
     * @brief Apply filters (e.g. minimum pressure, pressure inference, etc.) to
     * the pressure at pos.
     *
     * @param pos The position of the current event
     * @param page The page the event is relative to
     * @return The filtered pressure.
     */
    double filterPressure(PositionInputData const& pos, XojPageView* page);

    /**
     * @brief Detects whether the current input event is to be used as a selection
     * rather than drawing
     */
    bool isCurrentTapSelection(InputEvent const& event) const;
};
