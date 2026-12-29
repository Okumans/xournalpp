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
    /// "The page" holds until the selection ends; a single object is aligned to the page in any case. The chosen object
    /// stays known when the target is another one, so that one can come back to it. Without one CHOSEN does nothing.
    void setTarget(AlignTo target);

    /// A click at a place on the page of the selection: the object there becomes the target, or no longer if it is
    /// that already. Attached arrows are clicked through: they are led by other objects. Elsewhere nothing happens.
    void clickAt(double x, double y);
    /// The second press of a double click there: it opens the object, which was not to be chosen by the first click
    void doublePressAt(double x, double y);
    /// Goes on to the next object in reading order, from the last one to none
    void chooseNext();

    /// To be called when the selection, or the size or place of its elements, has changed, and before the style bar is
    /// told. Looks at the elements once; the actions and offer() tell the result
    void selectionChanged();
    /// What can be done with the selection
    const AlignOffer& offer() const { return currentOffer; }

private:
    struct Situation {
        std::vector<AlignUnit> units;
        std::optional<size_t> chosen;  ///< which of the units
        AlignTo wanted;
    };
    /// What there is to align, nothing without a selection
    std::optional<Situation> situation() const;
    /// The caller holds the document lock
    Situation situationOf(const std::vector<Element*>& elements) const;
    /// The unit at a place on the page of the selection
    std::optional<size_t> unitAt(const Situation& s, double x, double y) const;
    /// Makes this the chosen object and the target; nullptr: none, and the target is what it was before
    void choose(const AlignUnit* unit);
    /// Tells everybody what has changed besides the selection
    void targetChanged();
    /// Shows on the canvas which object the others are lined up with
    void showPin(const std::optional<Situation>& s) const;
    using MovesOf = std::function<std::vector<Move>(const Situation&)>;
    /// Moves the units of the selection as one undo step, if there is a move to make
    void move(const MovesOf& movesOf, std::string description);

    Control& control;
    /// The elements of the selection for which the page was chosen
    std::unordered_set<ElementId> pageChosenFor;
    /// An element of the chosen object. By id: another element may take the place of one (undo), with the same id
    std::optional<ElementId> chosen;
    bool toChosen = false;  ///< the chosen object is also what the others are aligned to
    AlignOffer currentOffer;
    xoj::util::Registration selectionEvents;
};

}  // namespace xoj::align
