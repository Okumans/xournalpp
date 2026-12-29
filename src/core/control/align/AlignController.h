/*
 * Xournal++
 *
 * The commands which line up the selection, and what of them can be used
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>       // for optional
#include <unordered_set>  // for unordered_set

#include "model/Ids.h"          // for ElementId
#include "util/Registration.h"  // for Registration

#include "Alignment.h"  // for AlignEdge, AlignTo

class Control;

namespace xoj::align {

class AlignController {
public:
    explicit AlignController(Control& control);

    /// Lines up the selection as one undo step. Nothing happens if everything is in place already
    void align(AlignEdge edge);
    /// "The page" holds until the selection ends; a single object is aligned to the page in any case
    void setTarget(AlignTo target);
    /// Enables the actions and sets their state for the selection there is now
    void selectionChanged();

private:
    struct Situation {
        std::vector<AlignUnit> units;
        AlignTo target;
        bool movable;
    };
    /// What there is to align, nothing without a selection
    std::optional<Situation> situation() const;

    Control& control;
    /// The elements of the selection for which the page was chosen
    std::unordered_set<ElementId> pageChosenFor;
    xoj::util::Registration selectionEvents;
};

}  // namespace xoj::align
