#include "LayerController.h"

#include <memory>        // for __shared_ptr_access, make...
#include <mutex>         // for unique_lock
#include <shared_mutex>  // for shared_lock
#include <utility>       // for move
#include <vector>        // for vector

#include "control/Control.h"                 // for Control
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "control/events/AppEvents.h"        // for AppEvents
#include "model/Document.h"                  // for Document
#include "model/DocumentWrite.h"             // for DocumentWrite
#include "model/Layer.h"                     // for Layer
#include "model/ShapeIds.h"                  // for remapIds
#include "model/XojPage.h"                   // for XojPage
#include "undo/EditRecorder.h"               // for EditRecorder
#include "undo/LayerRenameUndoAction.h"      // for LayerRenameUndoAction
#include "undo/UndoAction.h"                 // for UndoActionPtr, UndoAction
#include "undo/UndoRedoHandler.h"            // for UndoRedoHandler
#include "util/Util.h"                       // for npos
#include "util/i18n.h"                       // for FS, _F

#include "LayerCtrlListener.h"  // for LayerCtrlListener

LayerController::LayerController(Control* control): control(control), selectedPage(npos) { this->shown.owner = this; }

void LayerController::ShownPage::layerListChanged() { this->owner->fireRebuildLayerMenu(); }
void LayerController::ShownPage::layerInUseChanged() { this->owner->fireSelectedLayerChanged(); }

void LayerController::listenToShownPage() {
    const PageRef page = getCurrentPage();
    if (page != this->shown.page.lock()) {
        this->shown.unregisterFromHandler();
        this->shown.page = page;
        if (page) {
            this->shown.registerToHandler(page);
        }
    }
}

void LayerController::documentChanged(DocumentChangeType type) {
    if (type == DOCUMENT_CHANGE_CLEARED || type == DOCUMENT_CHANGE_COMPLETE) {
        listenToShownPage();
        fireRebuildLayerMenu();
    }
}

void LayerController::pageSelected(size_t page) {
    const bool another = this->selectedPage != page;
    this->selectedPage = page;
    // Another page may have the same number now
    listenToShownPage();
    if (another) {
        fireRebuildLayerMenu();
    }
}

LayerController::~LayerController() {
    for (LayerCtrlListener* l: this->listener) {
        l->handler = nullptr;
    }
}

void LayerController::addListener(LayerCtrlListener* listener) { this->listener.push_back(listener); }

void LayerController::removeListener(LayerCtrlListener* listener) { this->listener.remove(listener); }

void LayerController::updateActions() {
    auto layer = getCurrentLayerId();
    auto maxLayer = getLayerCount();

    auto* actionDB = control->getActionDatabase();
    if (!actionDB) {
        return;  // Without a window, there are no actions
    }

    // Nothing goes below the background, and it cannot be copied
    actionDB->enableAction(Action::LAYER_NEW_BELOW_CURRENT, layer > 0);
    actionDB->enableAction(Action::LAYER_COPY, layer > 0);
    actionDB->enableAction(Action::LAYER_DELETE, layer > 0);
    actionDB->enableAction(Action::LAYER_MERGE_DOWN, layer > 1);
    actionDB->enableAction(Action::LAYER_MOVE_UP, layer < maxLayer);
    actionDB->enableAction(Action::LAYER_MOVE_DOWN, layer > 1);
    actionDB->enableAction(Action::MOVE_SELECTION_LAYER_UP, layer < maxLayer);
    actionDB->enableAction(Action::MOVE_SELECTION_LAYER_DOWN, layer > 1);
    actionDB->enableAction(Action::LAYER_GOTO_NEXT, layer < maxLayer);
    actionDB->enableAction(Action::LAYER_GOTO_PREVIOUS, layer > 0);
    actionDB->enableAction(Action::LAYER_GOTO_TOP, layer < maxLayer);

    actionDB->setActionState(Action::LAYER_ACTIVE, layer);
}

void LayerController::fireRebuildLayerMenu() {
    for (LayerCtrlListener* l: this->listener) {
        l->rebuildLayerMenu();
    }
    updateActions();
}

void LayerController::fireLayerVisibilityChanged() {
    // No undo step tells that the page looks different
    control->getEvents().noteEdited(control->getCurrentPage());

    for (LayerCtrlListener* l: this->listener) {
        l->layerVisibilityChanged();
    }

    if (const PageRef page = getCurrentPage()) {
        page->fireLayersLookChanged();
    }
}

void LayerController::fireSelectedLayerChanged() {
    for (LayerCtrlListener* l: this->listener) {
        l->updateSelectedLayer();
    }
    updateActions();
}

/**
 * Show all layer on the current page
 */
void LayerController::showAllLayer() { showOrHideAllLayer(true); }

/**
 * Hide all layer on the current page
 */
void LayerController::hideAllLayer() { showOrHideAllLayer(false); }

/**
 * Show / Hide all layer on the current page
 */
void LayerController::showOrHideAllLayer(bool show) {
    {
        const DocumentWrite write(*control->getDocument());
        PageRef page = getCurrentPage();
        if (!page) {
            return;
        }
        for (Layer::Index i = 1; i <= page->getLayerCount(); i++) {
            page->setLayerVisible(write, i, show);
        }
    }

    fireLayerVisibilityChanged();
}

auto LayerController::startCommand() -> PageRef {
    control->clearSelectionEndText();
    listenToShownPage();
    return getCurrentPage();
}

void LayerController::finishCommand(EditRecorder& edit, std::string text) {
    edit.tell();
    control->getUndoRedoHandler()->addUndoAction(edit.finish(std::move(text)));
}

void LayerController::addNewLayer(bool belowCurrentLayer) {
    const PageRef page = startCommand();
    if (!page || (belowCurrentLayer && page->getSelectedLayerId() == 0)) {
        return;  // There is no layer below the background
    }
    EditRecorder edit(*control->getDocument());
    edit.insertLayer(page, std::make_unique<Layer>(), page->getSelectedLayerId() - (belowCurrentLayer ? 1 : 0));
    finishCommand(edit, _("Insert layer"));
}

/// Whether nobody could tell this layer from the one which takes the place of the last layer
static auto isLikeNew(const Layer& layer) -> bool {
    return !layer.isAnnotated() && !layer.hasName() && layer.isVisible() && layer.getExtras().empty();
}

void LayerController::deleteCurrentLayer() {
    const PageRef page = startCommand();
    if (!page || page->getSelectedLayerId() == 0) {
        return;
    }
    Layer& layer = *page->getSelectedLayer();
    if (page->getLayerCount() == 1 && isLikeNew(layer)) {
        return;
    }
    EditRecorder edit(*control->getDocument());
    edit.removeLayer(page, layer);
    finishCommand(edit, _("Delete layer"));
}

void LayerController::moveCurrentLayer(bool up) {
    if (const PageRef page = getCurrentPage()) {
        const Layer::Index id = page->getSelectedLayerId();
        // Nothing goes below the background, which is 0 and stays where it is
        moveLayerTo(id, up || id == 0 ? id + 1 : id - 1);
    }
}

void LayerController::moveLayerTo(Layer::Index oldLayerId, Layer::Index newLayerId) {
    const PageRef page = startCommand();
    const Layer::Index count = page ? page->getLayerCount() : 0;
    if (oldLayerId == 0 || newLayerId == 0 || oldLayerId == newLayerId || oldLayerId > count || newLayerId > count) {
        return;
    }
    EditRecorder edit(*control->getDocument());
    edit.moveLayer(page, *page->getLayers()[oldLayerId - 1], newLayerId - 1);
    finishCommand(edit, _("Move layer"));
}

void LayerController::mergeCurrentLayerDown() {
    const PageRef page = startCommand();
    if (!page || page->getSelectedLayerId() < 2) {
        return;  // The background takes no elements
    }
    const Layer::Index below = page->getSelectedLayerId() - 1;
    Layer& upper = *page->getSelectedLayer();
    Layer& lower = *page->getLayers()[below - 1];

    InsertionOrderRef onTop;
    for (const Element* e: upper.getElementsView()) {
        onTop.emplace_back(e);
    }
    EditRecorder edit(*control->getDocument());
    {
        // Nobody sees or saves the elements on one layer and the layers of the other state
        EditRecorder::Together together(edit);
        edit.move(page, upper, page, lower, onTop);
        edit.removeLayer(page, upper);
        edit.useLayer(page, below);
    }
    finishCommand(edit, _("Merge layer down"));
}

void LayerController::copyCurrentLayer() {
    const PageRef page = startCommand();
    if (!page || page->getSelectedLayerId() == 0) {
        return;
    }
    std::unique_ptr<Layer> copy(page->getSelectedLayer()->clone());
    xoj::shape::remapIds(copy->getElements());

    EditRecorder edit(*control->getDocument());
    edit.insertLayer(page, std::move(copy), page->getSelectedLayerId());
    finishCommand(edit, _("Insert layer"));
}

auto LayerController::getCurrentPage() const -> PageRef { return control->getDocument()->getPage(selectedPage); }

auto LayerController::getCurrentPageId() const -> size_t { return selectedPage; }

void LayerController::setLayerVisible(Layer::Index layerId, bool visible) {
    {
        const DocumentWrite write(*control->getDocument());
        PageRef page = getCurrentPage();
        if (!page) {
            return;
        }
        page->setLayerVisible(write, layerId, visible);
    }
    fireLayerVisibilityChanged();
}

/**
 * Switch to a layer
 *
 * @param hideShow	Auto hide / show other layers,
 * 					as it was before the advance layer menu
 * @param clearSelection Clear / keep current selection before switching layers.
 */
void LayerController::switchToLay(Layer::Index layerId, bool hideShow, bool clearSelection) {
    if (clearSelection) {
        control->clearSelectionEndText();
    }

    PageRef p = getCurrentPage();
    if (!p) {
        return;
    }
    {
        const DocumentWrite write(*control->getDocument());
        p->setSelectedLayerId(write, layerId);
        if (hideShow) {
            for (Layer::Index i = 1; i <= p->getLayerCount(); i++) {
                p->setLayerVisible(write, i, i <= layerId);
            }
        }
    }
    fireSelectedLayerChanged();
    if (hideShow) {
        fireLayerVisibilityChanged();
    }
}

/**
 * @return Layer count of the current page
 */
auto LayerController::getLayerCount() const -> Layer::Index {
    PageRef page = getCurrentPage();
    if (!page) {
        return 0;
    }

    return page->getLayerCount();
}

/**
 * @return Current layer ID
 */
auto LayerController::getCurrentLayerId() const -> Layer::Index {
    PageRef page = getCurrentPage();
    if (!page) {
        return 0;
    }
    return page->getSelectedLayerId();
}

/// Make sure the document's mutex is locked when calling this
static auto getLayerNameOnPage(const PageRef& page, Layer::Index id) -> std::string {
    if (page == nullptr || id > page->getLayerCount()) {
        return "Unknown layer name";
    } else if (id == 0) {  // If is background
        return page->getBackgroundName();
    } else if (auto layer = page->getLayersView()[id - 1]; layer->hasName()) {
        return layer->getName();
    } else {
        return FS(_F("Layer {1}") % static_cast<long>(id));
    }
}

auto LayerController::getCurrentLayerName() const -> std::string {
    auto lock = std::shared_lock(*control->getDocument());
    return getLayerNameOnPage(getCurrentPage(), getCurrentLayerId());
}
auto LayerController::getLayerNameById(Layer::Index id) const -> std::string {
    auto lock = std::shared_lock(*control->getDocument());
    return getLayerNameOnPage(getCurrentPage(), id);
}

void LayerController::renameLayer(Layer::Index id, const std::string& newName) {
    PageRef page = getCurrentPage();
    if (!page || id > page->getLayerCount() || newName == getLayerNameById(id)) {
        return;
    }

    std::unique_ptr<LayerRenameUndoAction> action;
    if (id == 0) {
        std::optional<std::string> oldName;
        if (page->backgroundHasName()) {
            oldName = page->getBackgroundName();
        }
        action = std::make_unique<LayerRenameUndoAction>(this, page, newName, std::move(oldName));
    } else {
        Layer* layer = page->getLayers()[id - 1];
        std::optional<std::string> oldName;
        if (layer->hasName()) {
            oldName = layer->getName();
        }
        action = std::make_unique<LayerRenameUndoAction>(this, layer, newName, std::move(oldName));
    }
    setLayerNameById(id, newName);
    control->getUndoRedoHandler()->addUndoAction(std::move(action));
}

void LayerController::setLayerNameById(Layer::Index id, const std::string& newName) {
    PageRef page = getCurrentPage();
    if (page == nullptr || id > page->getLayerCount()) {
        return;
    }

    {
        const DocumentWrite write(*control->getDocument());
        if (id == 0) {  // Background
            page->setBackgroundName(write, newName);
        } else {  // Any other layer
            page->getLayers()[id - 1]->setName(write, newName);
        }
    }

    fireRebuildLayerMenu();
}
