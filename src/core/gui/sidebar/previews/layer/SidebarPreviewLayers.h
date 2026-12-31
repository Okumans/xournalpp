/*
 * Xournal++
 *
 * Previews of the layers in the current page (compact rows, drag-to-reorder, pinned background footer)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <utility>

#include <gtk/gtk.h>

#include "control/layer/LayerCtrlListener.h"
#include "gui/sidebar/previews/base/SidebarPreviewBase.h"
#include "gui/sidebar/previews/base/SidebarReorderDnd.h"
#include "model/Layer.h"
#include "util/raii/GObjectSPtr.h"

class Control;
class LayerController;
class SidebarPreviewLayerEntry;

class SidebarPreviewLayers: public SidebarPreviewBase, public LayerCtrlListener, private SidebarReorderDnd::Client {
public:
    SidebarPreviewLayers(Control* control, bool stacked);
    ~SidebarPreviewLayers() override;

public:
    void rebuildLayerMenu() override;
    void layerVisibilityChanged() override;
    void updateSelectedLayer() override;

public:
    void enableSidebar() override;
    void updatePreviews() override;

    void layerSelected(Layer::Index layerIndex);
    void layerVisibilityChanged(Layer::Index layerIndex, bool enabled);
    void openRenameDialog(Layer::Index targetLayerId);
    void openBackgroundContextMenu(GtkWidget* sourceWidget, double x, double y);

    /**
     * Moves a layer to a gap between the rows: 0 is above the top row, the number of rows is below the bottom one
     */
    bool moveLayerToGap(Layer::Index draggedLayerId, size_t visualGap);

public:
    // DocumentListener interface
    void pageSizeChanged(size_t page) override;
    void pageChanged(size_t page) override;

private:
    size_t getEntryCount() const override;
    void forEachEntry(const std::function<void(SidebarPreviewBaseEntry&)>& visit) override;
    std::optional<graphene_rect_t> getEntryBounds(size_t index) override;

    void attachLayerRowControllers(SidebarPreviewLayerEntry* entry);
    void attachBackgroundControllers(SidebarPreviewLayerEntry* entry);
    /// The gap a drop at height y goes into, and the line that shows it
    std::pair<size_t, double> findGap(double y) const;
    /// Whether the layer of this gap is where it is already
    bool isNoOpMove(Layer::Index layerId, size_t visualGap) const;
    /// The layer of a row of the list box: the top row holds the top layer
    Layer::Index layerOfRow(GtkWidget* row) const;

    GdkContentProvider* prepareDrag(GtkWidget* item) override;
    void dragStarted(GtkWidget* item) override;
    GtkWidget* createDragIcon(GtkWidget* item) const override;
    void dragEnded() override;
    std::optional<SidebarReorderDnd::Line> getDropLine(const GValue* payload, double x, double y) const override;
    bool drop(const GValue* payload, double x, double y) override;

    LayerController* lc = nullptr;
    bool stacked = false;

    /// The rows of the list, from the top. The background is not one of them
    std::vector<std::unique_ptr<SidebarPreviewLayerEntry>> previews;

    GtkListBox* listBox = nullptr;
    GtkWidget* bgFooterContainer = nullptr;
    std::unique_ptr<SidebarPreviewLayerEntry> bgEntry;

    xoj::util::GObjectSPtr<GtkPopoverMenu> backgroundContextMenu;
    xoj::util::GObjectSPtr<GSimpleActionGroup> bgActionGroup;

    Layer::Index activeDraggedLayerId = 0;

    std::unique_ptr<SidebarReorderDnd> reorder;
};
