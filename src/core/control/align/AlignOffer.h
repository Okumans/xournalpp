/*
 * Xournal++
 *
 * What of "Align" can be done with a selection, and what there is to say about it. No GTK, no document changes.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <span>     // for span
#include <string>   // for string
#include <variant>  // for variant
#include <vector>   // for vector

#include "Alignment.h"  // for AlignEdge, AlignTo, AlignUnit, SpaceAxis

namespace xoj::align {

/// Everything one can ask for: line up, make the spaces equal, or say what to line up with
using AlignCommand = std::variant<AlignEdge, SpaceAxis, AlignTo>;

struct AlignOffer {
    bool align = false;
    bool space = false;
    bool choose = false;  ///< whether one of the objects can be chosen for the others to line up with
    /// What there is to line up with. Empty if nothing can be aligned
    std::vector<AlignTo> targets;
    AlignTo target = AlignTo::SELECTION;
    /// Sentences for the user: what is special about this selection, and why something cannot be used
    std::vector<std::string> notes;

    bool allows(const AlignCommand& command) const;
};

/**
 * @param wanted what the user wants to align to. A single object is aligned to the page in any case
 * @param oneIsChosen one of the units is the chosen object. Without one, CHOSEN cannot be had
 */
AlignOffer offerFor(std::span<const AlignUnit> units, AlignTo wanted, bool oneIsChosen);

}  // namespace xoj::align
