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
#include <memory>   // for weak_ptr
#include <string>   // for string

#include "model/DocumentChangeType.h"  // for DocumentChangeType
#include "model/DocumentListener.h"    // for DocumentListener
#include "model/Layer.h"               // for Layer, Layer::Index
#include "model/PageListener.h"        // for PageListener
#include "model/PageRef.h"             // for PageRef
#include "util/ListenerList.h"         // for ListenerList

class LayerCtrlListener;
class Control;
class EditRecorder;

class LayerController: public DocumentListener {
public:
    LayerController(Control* control);
    /// Listeners may outlive the controller: they forget it
    ~LayerController() override;

public:
    void documentChanged(DocumentChangeType type) override;
    void pageSelected(size_t page) override;

    // Listener handling
public:
    /// Listeners may come and go while they are told something, see ListenerList
    void addListener(LayerCtrlListener* listener);
    void removeListener(LayerCtrlListener* listener);
    void fireRebuildLayerMenu();

protected:
    /// The visibility of layers of this page has changed
    void fireLayerVisibilityChanged(const PageRef& page);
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
    /**
     * Makes a layer of this page the one in use. The caller names the page: it need not be the current one (what is
     * selected may lie on another, and scrolling changes the current one at any time).
     *
     * @param layerId at most the number of layers of the page, 0 for the background
     * @param hideShow hide the layers above it and show the others
     * @param clearSelection end the selection and the text being edited first
     */
    void switchToLay(const PageRef& page, Layer::Index layerId, bool hideShow = false, bool clearSelection = true);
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

    /// Every command of the user which changes the layers starts here: ends what is being edited
    /// @return the page shown, or nullptr if there is none
    PageRef startCommand();
    /// ... and ends here: the views are told and the undo step is added
    void finishCommand(EditRecorder& edit, std::string text);

    /// The menu and the sidebar show the layers of this page
    struct ShownPage: PageListener {
        void layerListChanged() override;
        void layerInUseChanged() override;
        LayerController* owner = nullptr;
        std::weak_ptr<XojPage> page;
    };
    void listenToShownPage();

    Control* control;
    ShownPage shown;

    xoj::util::ListenerList<LayerCtrlListener> listeners;

    size_t selectedPage;

    friend class LayerRenameUndoAction;
};
