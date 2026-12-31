/*
 * Xournal++
 *
 * A Sidebar page preview card widget
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>

#include <gtk/gtk.h>

#include "gui/sidebar/previews/base/SidebarPreviewBaseEntry.h"
#include "gui/widgets/FlowLayout.h"
#include "model/PageRef.h"
#include "util/raii/GObjectSPtr.h"

class SidebarPreviewPages;

class SidebarPreviewPageEntry: public SidebarPreviewBaseEntry {
public:
    SidebarPreviewPageEntry(SidebarPreviewPages* sidebar, const PageRef& page, size_t index);
    ~SidebarPreviewPageEntry() override = default;

public:
    double getPreviewZoom() const override;
    void updateSize() override;
    GtkWidget* getWidget() const override;
    GtkWidget* getCardBox() const { return this->cardBox; }

    /// The size of the miniature of a page
    static xoj::widgets::FlowLayout::Size miniatureSize(const XojPage& page, double maxZoom);

    PreviewRenderType getRenderType() const override;

    void setIndex(size_t index);
    size_t getIndex() const;

    void setCurrent(bool current);
    void setMultiSelected(bool multiSelected);
    void setDragging(bool dragging);
    void updateNumberingStyle();

    bool isSelected() const;
    double getZoom() const;

protected:
    SidebarPreviewPages* sidebar;

private:
    void updateA11y();

    size_t index = 0;
    bool current = false;
    bool multiSelected = false;

    xoj::util::WidgetSPtr item;  ///< The item of the list, with the card in it
    GtkWidget* cardBox = nullptr;
    GtkWidget* thumbFrame = nullptr;
    GtkWidget* selectBadge = nullptr;
    GtkWidget* numberOverlay = nullptr;
    GtkWidget* numberLabel = nullptr;

    friend class PreviewJob;
    friend class SidebarPreviewPages;
};
