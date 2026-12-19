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

    /// To be called whenever something the state depends on changed (tool, tool settings, selection, undo history)
    void notifyChanged();

private:
    Control* control;
    std::function<void()> listener;
};

}  // namespace xoj::shapestyle
