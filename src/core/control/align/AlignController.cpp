#include "AlignController.h"

#include <memory>        // for make_unique
#include <shared_mutex>  // for shared_lock
#include <utility>       // for move

#include "control/Control.h"                      // for Control
#include "control/RememberedSelection.h"          // for RememberedSelection
#include "control/actions/ActionDatabase.h"       // for ActionDatabase
#include "control/events/AppEvents.h"             // for AppEvents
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
            }
        })) {}

auto AlignController::situation() const -> std::optional<Situation> {
    const EditSelection* selection = selectionOf(control);
    if (!selection) {
        return std::nullopt;
    }
    Situation s;
    std::vector<Element*> elements;
    {
        std::shared_lock lock(*control.getDocument());
        elements = elementsOf(*selection);
        s.units = unitsOf(elements);
    }
    s.pageChosen = !pageChosenFor.empty() && pageChosenFor == idsOf(elements);
    return s;
}

void AlignController::selectionChanged() {
    ActionDatabase* actions = control.getActionDatabase();
    if (!actions) {
        return;
    }
    const auto s = situation();
    currentOffer = s ? offerFor(s->units, s->pageChosen) : AlignOffer{};
    actions->enableAction(Action::ALIGN_SELECTION, currentOffer.align);
    actions->enableAction(Action::ALIGN_TO, currentOffer.align);
    actions->enableAction(Action::SPACE_SELECTION, currentOffer.space);
    if (s) {
        actions->setActionState(Action::ALIGN_TO, currentOffer.target);
    }
}

void AlignController::setTarget(AlignTo target) {
    if (const EditSelection* selection = selectionOf(control)) {
        pageChosenFor = target == AlignTo::PAGE ? idsOf(elementsOf(*selection)) : decltype(pageChosenFor){};
    }
    selectionChanged();
    control.getStyleBarController()->notifyChanged();
}

void AlignController::align(AlignEdge edge) {
    const EditSelection* selection = selectionOf(control);
    if (!selection) {
        return;
    }
    const PageRef page = selection->getSourcePage();
    move(
            [edge, page, toPage = currentOffer.target == AlignTo::PAGE](const std::vector<AlignUnit>& units) {
                const auto target = toPage ? Rectangle<double>(0, 0, page->getWidth(), page->getHeight()) :
                                             boundsOf(units).value_or(Rectangle<double>{});
                return xoj::align::align(units, edge, target);
            },
            _("Align"));
}

void AlignController::spaceEvenly(SpaceAxis axis) {
    move([axis](const std::vector<AlignUnit>& units) { return xoj::align::spaceEvenly(units, axis); },
         _("Space evenly"));
}

void AlignController::move(const MovesOf& movesOf, std::string description) {
    const EditSelection* selection = selectionOf(control);
    const auto s = situation();
    if (!selection || !s || movesOf(s->units).empty()) {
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
        const auto units = unitsOf(elements);
        for (const Move& m: movesOf(units)) {
            for (Element* e: units[m.unit].elements) {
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
