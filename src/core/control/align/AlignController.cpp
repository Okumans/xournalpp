#include "AlignController.h"

#include <algorithm>      // for any_of, find, find_if
#include <memory>         // for make_unique
#include <shared_mutex>   // for shared_lock
#include <span>           // for span
#include <unordered_map>  // for unordered_map
#include <utility>        // for move

#include "control/Control.h"                      // for Control
#include "control/RememberedSelection.h"          // for RememberedSelection
#include "control/actions/ActionDatabase.h"       // for ActionDatabase
#include "control/events/AppEvents.h"             // for AppEvents
#include "control/interaction/PickAt.h"           // for pickAt, PickLayer
#include "control/stylebar/StyleBarController.h"  // for StyleBarController
#include "control/tools/EditSelection.h"          // for EditSelection
#include "gui/MainWindow.h"                       // for MainWindow
#include "gui/XournalView.h"                      // for XournalView
#include "model/Document.h"                       // for Document
#include "model/DocumentWrite.h"                  // for DocumentWrite
#include "model/Element.h"                        // for Element
#include "model/Layer.h"                          // for Layer
#include "model/XojPage.h"                        // for XojPage
#include "undo/GeometryUndoAction.h"              // for GeometryUndoAction
#include "undo/UndoRedoHandler.h"                 // for UndoRedoHandler
#include "util/Range.h"                           // for Range
#include "util/i18n.h"                            // for _

using xoj::util::Rectangle;

namespace xoj::align {
namespace {
EditSelection* selectionOf(const Control& control) {
    const MainWindow* win = control.getWindow();
    return win && win->getXournal() ? win->getXournal()->getSelection() : nullptr;
}

std::unordered_set<ElementId> idsOf(const std::vector<Element*>& elements) {
    std::unordered_set<ElementId> ids;
    for (const Element* e: elements) {
        ids.insert(e->getElementId());
    }
    return ids;
}

/// The selected elements as their layer has them, to be changed. The selection shows them only
std::vector<Element*> elementsOf(const EditSelection& selection) {
    const auto view = selection.getElementsView();
    const std::unordered_set<const Element*> selected(view.begin(), view.end());
    std::vector<Element*> result;
    // The selection names its layer const: take it from the page, which lets its elements be changed
    for (Layer* layer: selection.getSourcePage()->getLayers()) {
        if (layer == selection.getSourceLayer()) {
            for (const auto& e: layer->getElements()) {
                if (selected.contains(e.get())) {
                    result.push_back(e.get());
                }
            }
        }
    }
    return result;
}
}  // namespace

AlignController::AlignController(Control& control):
        control(control), selectionEvents(control.getEvents().subscribe([this](const xoj::events::ChangeSet& changes) {
            // Told when the main loop is idle: a selection which was only built again is there by then
            if (changes.selection && !selectionOf(this->control)) {
                this->pageChosenFor.clear();
                this->chosen.reset();
                this->toChosen = false;
            }
        })) {}

auto AlignController::situation() const -> std::optional<Situation> {
    const EditSelection* selection = selectionOf(control);
    if (!selection) {
        return std::nullopt;
    }
    std::shared_lock lock(*control.getDocument());
    return situationOf(elementsOf(*selection));
}

auto AlignController::situationOf(const std::vector<Element*>& elements) const -> Situation {
    Situation s{unitsOf(elements), std::nullopt, AlignTo::SELECTION};
    if (chosen && s.units.size() > 1) {
        const auto unit = std::ranges::find_if(s.units, [&](const AlignUnit& u) {
            return std::ranges::any_of(u.elements, [&](const Element* e) { return e->getElementId() == *chosen; });
        });
        if (unit != s.units.end()) {
            s.chosen = static_cast<size_t>(unit - s.units.begin());
        }
    }
    if (toChosen && s.chosen) {
        s.wanted = AlignTo::CHOSEN;
    } else if (!pageChosenFor.empty() && pageChosenFor == idsOf(elements)) {
        s.wanted = AlignTo::PAGE;
    }
    return s;
}

void AlignController::selectionChanged() {
    ActionDatabase* actions = control.getActionDatabase();
    if (!actions) {
        return;
    }
    const auto s = situation();
    if (s && !s->chosen) {
        // It has left the selection, or is the only object in it. Without a selection it is too early to say: undo and
        // the commands build it again
        chosen.reset();
        toChosen = false;
    }
    currentOffer = s ? offerFor(s->units, s->wanted, s->chosen.has_value()) : AlignOffer{};
    actions->enableAction(Action::ALIGN_SELECTION, currentOffer.align);
    actions->enableAction(Action::ALIGN_TO, currentOffer.align);
    actions->enableAction(Action::ALIGN_TO_CHOSEN, currentOffer.allows(AlignTo::CHOSEN));
    actions->enableAction(Action::ALIGN_TO_NEXT, currentOffer.choose);
    actions->enableAction(Action::SPACE_SELECTION, currentOffer.space);
    if (s) {
        actions->setActionState(Action::ALIGN_TO, currentOffer.target);
        actions->setActionState(Action::ALIGN_TO_CHOSEN, currentOffer.target);
    }
    showPin(s);
}

void AlignController::showPin(const std::optional<Situation>& s) const {
    EditSelection* selection = selectionOf(control);
    if (!selection) {
        return;
    }
    std::optional<Rectangle<double>> area;
    if (s && s->chosen && currentOffer.target == AlignTo::CHOSEN) {
        std::shared_lock lock(*control.getDocument());
        Range range;
        for (const Element* e: s->units[*s->chosen].elements) {
            range = range.unite(Range(e->getSelectionBounds()));  // with the line width, as the frame of the selection
        }
        area = Rectangle<double>(range);
    }
    selection->setPinned(area);
}

void AlignController::targetChanged() {
    selectionChanged();
    control.getStyleBarController()->notifyChanged();
}

void AlignController::choose(const AlignUnit* unit) {
    chosen = unit ? std::optional(unit->elements.front()->getElementId()) : std::nullopt;
    toChosen = chosen.has_value();
    targetChanged();
}

auto AlignController::unitAt(const Situation& s, double x, double y) const -> std::optional<size_t> {
    using namespace xoj::interaction;
    std::unordered_map<const Element*, size_t> unitOf;
    for (size_t i = 0; i < s.units.size(); ++i) {
        for (const Element* e: s.units[i].elements) {
            unitOf.emplace(e, i);
        }
    }
    PickLayer selected;  // back to front, as pickAt wants them
    const EditSelection* selection = selectionOf(control);
    for (const Element* e: selection->getElementsView()) {
        if (unitOf.contains(e)) {
            selected.elements.push_back(e);
        }
    }
    // As a double click on the selection finds what to open: generous, and inside a hollow shape too
    const HitContext ctx{control.getWindow()->getXournal()->getZoom(), HitPurpose::Activate};
    std::shared_lock lock(*control.getDocument());
    const Element* found = pickAt(std::span(&selected, 1), x, y, ctx, {.interior = true}).element;
    return found ? std::optional(unitOf.at(found)) : std::nullopt;
}

void AlignController::clickAt(double x, double y) {
    const auto s = situation();
    if (!s || !currentOffer.choose) {
        return;
    }
    if (const auto unit = unitAt(*s, x, y)) {
        const bool isTarget = currentOffer.target == AlignTo::CHOSEN && s->chosen == unit;
        choose(isTarget ? nullptr : &s->units[*unit]);
    }
}

void AlignController::doublePressAt(double x, double y) {
    if (const auto s = situation(); s && s->chosen && unitAt(*s, x, y)) {
        choose(nullptr);
    }
}

void AlignController::chooseNext() {
    const auto s = situation();
    if (!s || !currentOffer.choose) {
        return;
    }
    const auto order = readingOrder(s->units);
    auto next = order.begin();
    if (currentOffer.target == AlignTo::CHOSEN && s->chosen) {
        next = std::ranges::find(order, *s->chosen) + 1;
    }
    choose(next == order.end() ? nullptr : &s->units[*next]);
    selectionOf(control)->ensurePinnedIsVisible();
}

void AlignController::setTarget(AlignTo target) {
    if (const EditSelection* selection = selectionOf(control)) {
        toChosen = target == AlignTo::CHOSEN && chosen;
        if (target != AlignTo::CHOSEN) {
            pageChosenFor = target == AlignTo::PAGE ? idsOf(elementsOf(*selection)) : decltype(pageChosenFor){};
        }
    }
    targetChanged();
}

void AlignController::align(AlignEdge edge) {
    const EditSelection* selection = selectionOf(control);
    if (!selection) {
        return;
    }
    const PageRef page = selection->getSourcePage();
    move(
            [edge, page, to = currentOffer.target](const Situation& s) {
                if (to == AlignTo::CHOSEN && s.chosen) {
                    return xoj::align::align(s.units, edge, s.units[*s.chosen].bounds, s.chosen);
                }
                const auto target = to == AlignTo::PAGE ? Rectangle<double>(0, 0, page->getWidth(), page->getHeight()) :
                                                          boundsOf(s.units).value_or(Rectangle<double>{});
                return xoj::align::align(s.units, edge, target);
            },
            _("Align"));
}

void AlignController::spaceEvenly(SpaceAxis axis) {
    move([axis](const Situation& s) { return xoj::align::spaceEvenly(s.units, axis); }, _("Space evenly"));
}

void AlignController::move(const MovesOf& movesOf, std::string description) {
    const EditSelection* selection = selectionOf(control);
    const auto s = situation();
    if (!selection || !s || movesOf(*s).empty()) {
        return;  // in place already: no undo step, and the file is not changed
    }
    const PageRef page = selection->getSourcePage();

    std::vector<Element*> elements;
    {
        std::shared_lock lock(*control.getDocument());
        elements = elementsOf(*selection);
    }
    // The style bar sees the same objects before and after: it does not go and come back
    const auto hold = control.getStyleBarController()->holdNotifications();
    const RememberedSelection remembered(control);
    // The elements are the page's again, with all that the selection had still to give them
    control.clearSelectionEndText(true);

    auto step = std::make_unique<GeometryUndoAction>(page, std::move(description));
    Range changed;
    {
        DocumentWrite write(*control.getDocument());
        const Situation now = situationOf(elements);
        for (const Move& m: movesOf(now)) {
            for (Element* e: now.units[m.unit].elements) {
                auto before = e->rememberGeometry();
                changed = changed.unite(Range(e->getBoundingBox()));
                e->move(m.dx, m.dy);
                changed = changed.unite(Range(e->getBoundingBox()));
                step->add(e, std::move(before), e->rememberGeometry());
            }
        }
    }
    if (changed.isValid()) {
        page->fireRangeChanged(changed);
    }
    control.getUndoRedoHandler()->addUndoAction(std::move(step));  // the attached arrows follow
    remembered.restore();
}

}  // namespace xoj::align
