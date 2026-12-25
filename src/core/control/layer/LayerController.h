/*
 * Xournal++
 *
 * Handler for layer selection and hiding / showing layer
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <list>     // for list
#include <string>   // for string

#include "model/DocumentChangeType.h"  // for DocumentChangeType
#include "model/DocumentListener.h"    // for DocumentListener
#include "model/Layer.h"               // for Layer, Layer::Index
#include "model/PageRef.h"             // for PageRef

class LayerCtrlListener;
class Control;

class LayerController: public DocumentListener {
public:
    LayerController(Control* control);
    /// Listeners may outlive the controller: they forget it
    ~LayerController() override;

public:
    void documentChanged(DocumentChangeType type) override;
    void pageSelected(size_t page) override;

public:
    /// Insert a layer, without adding an UndoAction
    void insertLayer(PageRef page, Layer* layer, Layer::Index layerPos);
    /// Remove a layer, without adding an UndoAction
    void removeLayer(PageRef page, Layer* layer);
    /// Moves a Layer to a new index, without adding an UndoAction. Assumes `layer` is in `page`
    void moveLayer(PageRef page, Layer* layer, Layer::Index newPos);
    /// Move every elements of topLayer onto bottomLayer and removes topLayer, without adding an UndoAction
    void mergeLayers(PageRef page, Layer* bottomLayer, Layer* topLayer);
    /// Move the given elements from `layer` to `freeLayer` and add `freeLayer` to the page at the given position
    void moveElementsFromLayerToFreeLayer(PageRef page, Layer* layer, const std::vector<const Element*>& elts,
                                          Layer* freeLayer, Layer::Index newLayerPos);

    // Listener handling
public:
    void addListener(LayerCtrlListener* listener);
    void removeListener(LayerCtrlListener* listener);
    void fireRebuildLayerMenu();

protected:
    void fireLayerVisibilityChanged();
    void fireSelectedLayerChanged();

    void updateActions();

public:
    /**
     * Show all layer on the current page
     */
    void showAllLayer();

    /**
     * Hide all layer on the current page
     */
    void hideAllLayer();

    /**
     * Show / Hide all layer on the current page
     */
    void showOrHideAllLayer(bool show);

    /// Adds a new layer above/below the active layer. Adds the appropriate UndoAction
    void addNewLayer(bool belowCurrentLayer);
    void deleteCurrentLayer();
    void copyCurrentLayer();
    void moveCurrentLayer(bool up);
    /// Moves layer oldLayerId (1-based, >= 1) so it sits at 1-based layer position newLayerId (1..layerCount).
    void moveLayerTo(Layer::Index oldLayerId, Layer::Index newLayerId);
    void mergeCurrentLayerDown();
    void switchToLay(Layer::Index layerId, bool hideShow = false, bool clearSelection = true);
    void setLayerVisible(Layer::Index layerId, bool visible);

    PageRef getCurrentPage() const;
    size_t getCurrentPageId() const;

    /**
     * @return Layer count of the current page
     */
    Layer::Index getLayerCount() const;

    /**
     * @return Current layer ID
     */
    Layer::Index getCurrentLayerId() const;

    /**
     * @return Current layer name
     */
    std::string getCurrentLayerName() const;

    /**
     * @return Get layer name by layer id
     */
    std::string getLayerNameById(Layer::Index id) const;

    /// Renames a layer of the current page (0 = Background) as the user does it: with an undo step, or not at all if it
    /// is called that already
    void renameLayer(Layer::Index id, const std::string& newName);

private:
    /**
     * Sets the name of the specified layer ID (0 = Background, 1..N = drawing layer) without changing active layer.
     */
    void setLayerNameById(Layer::Index id, const std::string& newName);

    Control* control;

    std::list<LayerCtrlListener*> listener;

    size_t selectedPage;

    friend class LayerRenameUndoAction;
};
