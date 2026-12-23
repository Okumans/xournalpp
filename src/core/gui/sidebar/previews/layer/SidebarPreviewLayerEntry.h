/*
 * Xournal++
 *
 * A compact horizontal layer preview row widget
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>

#include <gtk/gtk.h>

#include "gui/sidebar/previews/base/SidebarPreviewBaseEntry.h"
#include "model/Layer.h"
#include "model/PageRef.h"

class SidebarPreviewLayers;

class SidebarPreviewLayerEntry: public SidebarPreviewBaseEntry {
public:
    SidebarPreviewLayerEntry(SidebarPreviewLayers* sidebar, const PageRef& page, Layer::Index layerId,
                             const std::string& layerName, bool stacked);
    ~SidebarPreviewLayerEntry() override;

public:
    double getPreviewZoom() const override;
    PreviewRenderType getRenderType() const override;
    Layer::Index getLayer() const override;
    /// The layer shown when the row was made, nullptr for the background. Only to be compared, never dereferenced.
    const Layer* getLayerIdentity() const { return this->layerIdentity; }
    GtkWidget* getWidget() const override;
    GtkWidget* getRowWidget() const { return this->rowWidget; }
    GtkWidget* getVisButton() const { return this->visButton; }

    void setVisibleState(bool visible);
    void setActiveState(bool active);
    void setDragging(bool dragging);
    /// What follows the pointer when the layer is dragged. It outlives this entry.
    GtkWidget* createDragIcon();
    void setLayerName(const std::string& name);

protected:

    SidebarPreviewLayers* sidebar;

private:
    void updateA11y();

    Layer::Index layerId = 0;
    const Layer* layerIdentity = nullptr;
    std::string layerName;
    bool stacked = false;
    bool visibleState = true;
    bool activeState = false;

    GtkWidget* rowWidget = nullptr;  ///< GtkListBoxRow (layers 1..N) or GtkBox (pinned background row 0)
    GtkWidget* thumbFrame = nullptr;
    GtkWidget* nameLabel = nullptr;
    GtkWidget* visButton = nullptr;
    gulong visToggleId = 0;

    friend class PreviewJob;
    friend class SidebarPreviewLayers;
};
