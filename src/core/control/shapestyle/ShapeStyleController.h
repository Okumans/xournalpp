/*
 * Xournal++
 *
 * Connects the shape style row to the selection or to the Shape tool
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function

#include "control/shapestyle/ShapeStyleModel.h"   // for RowMode, ShapeStyleSummary, ShapeStyleEdit
#include "control/shapestyle/ShapeStyleSource.h"  // for ShapeStyleSource

class Control;

namespace xoj::shapestyle {

class ShapeStyleController: public ShapeStyleSource {
public:
    explicit ShapeStyleController(Control* control);

    /// Selection if the selection holds at least one shape, else Tool if the tool selected in the toolbar is the Shape
    /// tool, else Hidden
    State state() const override;

    /// Routes the edit by state().mode; Hidden does nothing
    void apply(const ShapeStyleEdit& edit) override;

    /// The row subscribes here. A new listener replaces the old one; an empty function unsubscribes.
    void setStateListener(std::function<void()> cb) override;

    /// To be called whenever something the state depends on changed (tool, tool settings, selection, undo history).
    /// A notification raised while the listener runs is remembered and delivered once more when it returns (what it
    /// raises during that second delivery is dropped). While apply() rebuilds the selection, the notifications are
    /// held back and sent once at the end.
    void notifyChanged();

private:
    /// The mode only: cheaper than state()
    RowMode mode() const;

    Control* control;
    std::function<void()> listener;
    bool inListener = false;
    bool holdNotifications = false;
    /// A notification came in while the listener was running
    bool pendingNotification = false;
};

}  // namespace xoj::shapestyle
