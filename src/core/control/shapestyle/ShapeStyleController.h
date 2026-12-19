/*
 * Xournal++
 *
 * Connects the shape style row to the selection or to the Shape tool
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <optional>    // for optional

#include "control/shapestyle/ShapeStyleModel.h"  // for RowMode, ShapeStyleSummary, ShapeStyleEdit
#include "model/ShapeTypes.h"                    // for ArrowHead

class Control;

namespace xoj::shapestyle {

class ShapeStyleController {
public:
    explicit ShapeStyleController(Control* control);

    struct State {
        RowMode mode = RowMode::Hidden;
        ShapeStyleSummary summary;
        /// The head the Shape tool draws (Tool mode only)
        std::optional<ArrowHead> toolHeadStyle;
    };

    /// Selection if the selection holds at least one shape, else Tool if the active tool is the Shape tool, else Hidden
    State state() const;

    /// Routes the edit by state().mode; Hidden does nothing
    void apply(const ShapeStyleEdit& edit);

    /// The row subscribes here. A new listener replaces the old one; an empty function unsubscribes.
    void setStateListener(std::function<void()> cb);

    /// To be called whenever something the state depends on changed (tool, tool settings, selection, undo history).
    /// A notification raised by the listener itself is dropped. While apply() rebuilds the selection, the
    /// notifications are held back and sent once at the end.
    void notifyChanged();

private:
    /// The mode only: cheaper than state()
    RowMode mode() const;

    Control* control;
    std::function<void()> listener;
    bool inListener = false;
    bool holdNotifications = false;
};

}  // namespace xoj::shapestyle
