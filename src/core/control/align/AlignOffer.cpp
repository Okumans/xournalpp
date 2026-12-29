#include "AlignOffer.h"

#include <algorithm>  // for any_of, find
#include <cstddef>    // for size_t

#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/i18n.h"               // for _, _F, FS

namespace xoj::align {
namespace {
template <class... F>
struct Overloaded: F... {
    using F::operator()...;
};
template <class... F>
Overloaded(F...) -> Overloaded<F...>;

std::vector<std::string> notesFor(std::span<const AlignUnit> units) {
    if (units.empty()) {
        // The units leave out only what is led by other elements
        return {_("Attached arrows follow their shapes.")};
    }
    std::vector<std::string> notes;
    if (units.size() == 1 && units.front().movable) {
        notes.emplace_back(_("One object is aligned to the page."));
    }
    if (std::ranges::any_of(units, [](const AlignUnit& u) { return !u.movable; })) {
        notes.emplace_back(_("Marks on PDF text stay on their words."));
    }
    size_t strokes = 0;
    size_t words = 0;
    for (const AlignUnit& u: units) {
        if (u.elements.size() > 1) {
            strokes += u.elements.size();
            ++words;
        }
    }
    if (words == 1) {
        notes.emplace_back(FS(_F("{1} strokes count as 1 object.") % strokes));
    } else if (words > 1) {
        notes.emplace_back(FS(_F("{1} strokes count as {2} objects.") % strokes % words));
    }
    return notes;
}
}  // namespace

bool AlignOffer::allows(const AlignCommand& command) const {
    return std::visit(Overloaded{[this](AlignEdge) { return align; }, [this](SpaceAxis) { return space; },
                                 [this](AlignTo t) { return std::ranges::find(targets, t) != targets.end(); }},
                      command);
}

AlignOffer offerFor(std::span<const AlignUnit> units, AlignTo wanted, bool oneIsChosen) {
    AlignOffer offer;
    offer.align = std::ranges::any_of(units, [](const AlignUnit& u) { return u.movable; });
    offer.space = canSpaceEvenly(units);
    const bool several = units.size() > 1;
    offer.choose = several && offer.align;
    if (offer.align) {
        if (several) {
            offer.targets.push_back(AlignTo::SELECTION);
        }
        if (several && oneIsChosen) {
            offer.targets.push_back(AlignTo::CHOSEN);
        }
        offer.targets.push_back(AlignTo::PAGE);
    }
    offer.target = !several ? AlignTo::PAGE : wanted == AlignTo::CHOSEN && !oneIsChosen ? AlignTo::SELECTION : wanted;
    offer.notes = notesFor(units);
    if (offer.choose) {
        offer.notes.insert(offer.notes.begin(),
                           offer.target == AlignTo::CHOSEN ?
                                   _("The chosen object stays where it is. Click another selected object to choose it "
                                     "instead.") :
                                   _("Click a selected object to line the others up with it."));
    }
    return offer;
}

}  // namespace xoj::align
