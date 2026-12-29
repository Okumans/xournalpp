/*
 * Xournal++
 *
 * The commands which line up the selection, and what of them can be used
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>     // for function
#include <optional>       // for optional
#include <string>         // for string
#include <unordered_set>  // for unordered_set
#include <vector>         // for vector

#include "model/Ids.h"          // for ElementId
#include "util/Registration.h"  // for Registration

#include "Alignment.h"  // for AlignEdge, AlignTo, SpaceAxis

class Control;

namespace xoj::align {

class AlignController {
public:
    explicit AlignController(Control& control);

    /// Lines up the selection as one undo step. Nothing happens if everything is in place already
    void align(AlignEdge edge);
    /// Gives the selection equal spaces as one undo step, or does nothing as above
    void spaceEvenly(SpaceAxis axis);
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
    using MovesOf = std::function<std::vector<Move>(const std::vector<AlignUnit>&)>;
    /// Moves the units of the selection as one undo step, if there is a move to make
    void move(const MovesOf& movesOf, std::string description);

    Control& control;
    /// The elements of the selection for which the page was chosen
    std::unordered_set<ElementId> pageChosenFor;
    xoj::util::Registration selectionEvents;
};

}  // namespace xoj::align
