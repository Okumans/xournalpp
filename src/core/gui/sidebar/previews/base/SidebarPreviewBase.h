/*
 * Xournal++
 *
 * Base class for prviews in the sidebar
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <optional>    // for optional

#include <gtk/gtk.h>  // for GtkWidget, GtkAllocation

#include "control/commands/CommandRegistry.h"  // for CommandMenu
#include "gui/menus/ContextMenuSection.h"      // for ContextMenuSection
#include "gui/sidebar/AbstractSidebarPage.h"  // for AbstractSidebarPage
#include "model/DocumentChangeType.h"         // for DocumentChangeType
#include "util/Util.h"
#include "util/raii/GObjectSPtr.h"
#include "util/raii/GSourceURef.h"

class PdfCache;
class SidebarPreviewBaseEntry;
class Control;

class SidebarPreviewBase: public AbstractSidebarPage {
public:
    /// Ids in sidebar.ui
    struct Menus {
        const char* context;     ///< Of a right click. Its last section is the one which deletes
        const char* moreButton;  ///< Has the other menu
        CommandMenu commands;    ///< Which commands of plugins are in both
    };
    SidebarPreviewBase(Control* control, const Menus& menus, const char* toolbarId);
    ~SidebarPreviewBase() override;

public:
    void enableSidebar() override;
    void disableSidebar() override;

    /**
     * Layout the pages to the current size of the sidebar
     */
    void layout() override;

    void sidebarShownChanged() override;

    void lookChanged() override;

    /**
     * Update the preview images
     */
    virtual void updatePreviews() = 0;

    /**
     * @overwrite
     */
    bool hasData() override;

    /**
     * @overwrite
     */
    GtkWidget* getWidget() override;

    /**
     * Gets the zoom factor for the previews
     */
    double getZoom() const;

    /**
     * Gets the PDF cache for preview rendering. UI thread only: a job takes its share when it is made.
     */
    std::shared_ptr<PdfCache> getCache();

    /// True only when this sidebar page is enabled, mapped, and the sidebar is shown
    bool isDisplayed() const;

public:
    // DocumentListener interface (only the part handled by SidebarPreviewBase)
    void documentChanged(DocumentChangeType type) override;
    void pageInserted(size_t number, const PageRef& page) override;
    void pageDeleted(size_t page) override;

protected:
    static bool scrollToPreviewCallback(SidebarPreviewBase* sidebar);
    bool tryScrollToPreview();
    void requestScrollToPreview();

    virtual size_t getEntryCount() const = 0;
    /// Calls the function for the entries there are. An item of the list can be without one while it is out of sight.
    virtual void forEachEntry(const std::function<void(SidebarPreviewBaseEntry&)>& visit) = 0;
    /// Where an item is in the content of the scrolled window. Nothing if the list has not been laid out yet.
    virtual std::optional<graphene_rect_t> getEntryBounds(size_t index) = 0;
    /// Whether these bounds stay. If not, layout() is to be called when they do: it goes on to the selected entry
    virtual bool areEntryBoundsFinal() const { return true; }
    GtkWidget* getScrolledContent() const;

    /// The width of the sidebar has changed
    void newWidth(double width);

public:
    /**
     * Opens a context menu, at the given position relative to sourceWidget.
     */
    void openPreviewContextMenu(GtkWidget* sourceWidget, double x, double y);

private:
    static void onMapped(GtkWidget*, SidebarPreviewBase* self);

    /// Does what was put off while the list was not on screen
    void catchUp();

    /// Zoom factor for previews (default 0.17 for page cards)
    double zoom = 0.17;

    /// last recorded width of the sidebar
    double lastWidth = -1;

    /**
     * For preview rendering
     */
    std::shared_ptr<PdfCache> cache;

    xoj::util::GSourceURef scrollIdle;
    bool pendingScrollToSelected = false;
    bool scrollRetryUsed = false;
    gulong mapSignalId = 0;
    gulong adjPageSizeSignalId = 0;

    /// The commands of plugins, in both menus
    ContextMenuSection commandSection;

protected:
    /// The scrollable area with the miniatures
    xoj::util::WidgetSPtr scrollableBox;

    /// Main box, containing the scrollable area, optional footer, and the toolbar.
    xoj::util::WidgetSPtr mainBox;

    /// The bottom toolbar widget (kept so subclasses can insert footers/selection bars right above it).
    GtkWidget* toolbarWidget = nullptr;

    /**
     * The context menu to display when a miniature is right-clicked.
     * It is a GtkPopoverMenu parented (gtk_widget_set_parent()) by this->mainBox.
     */
    xoj::util::GObjectSPtr<GtkPopoverMenu> contextMenu;

    /**
     * The currently selected entry in the sidebar, starting from 0
     * -1 means no valid selection
     */
    size_t selectedEntry = npos;

    /**
     * The sidebar is enabled
     */
    bool enabled = false;
};
