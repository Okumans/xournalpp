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

#include "AlignOffer.h"  // for AlignOffer
#include "Alignment.h"   // for AlignEdge, AlignTo, AlignUnit, SpaceAxis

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
    /// To be called when the selection, or the size or place of its elements, has changed, and before the style bar is
    /// told. Looks at the elements once; the actions and offer() tell the result
    void selectionChanged();
    /// What can be done with the selection
    const AlignOffer& offer() const { return currentOffer; }

private:
    struct Situation {
        std::vector<AlignUnit> units;
        bool pageChosen;
    };
    /// What there is to align, nothing without a selection
    std::optional<Situation> situation() const;
    using MovesOf = std::function<std::vector<Move>(const std::vector<AlignUnit>&)>;
    /// Moves the units of the selection as one undo step, if there is a move to make
    void move(const MovesOf& movesOf, std::string description);

    Control& control;
    /// The elements of the selection for which the page was chosen
    std::unordered_set<ElementId> pageChosenFor;
    AlignOffer currentOffer;
    xoj::util::Registration selectionEvents;
};

}  // namespace xoj::align
