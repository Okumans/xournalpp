/*
 * Xournal++
 *
 * The Sidebar
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>      // for size_t
#include <memory>       // for unique_ptr
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

#include <gtk/gtk.h>  // for GtkWidget, Gtk...

#include "control/settings/SettingsListeners.h"  // for SettingsListeners
#include "model/DocumentChangeType.h"            // for DocumentChange...
#include "model/DocumentListener.h"              // for DocumentListener
#include "util/Registration.h"                   // for Registration
#include "util/raii/GSourceURef.h"               // for GSourceURef

#include "SidebarTabs.h"  // for SidebarTabListener
#include "TabRow.h"       // for TabRow

class AbstractSidebarPage;
class Control;
class GladeGui;

/// The row of tabs and the contents of the open one. Which tabs there are is up to SidebarTabs
class Sidebar: public DocumentListener, private SidebarTabListener {
public:
    Sidebar(GladeGui* gui, Control* control, SidebarTabs& registry);
    ~Sidebar() override;

public:
    /**
     * Layout sidebar
     */
    void layout();

    /// The whole sidebar was hidden or shown
    void shownChanged();

    /**
     * A page was selected, so also select this page in the sidebar
     */
    void selectPageNr(size_t page, size_t pdfPage);

    /// Returns sorted 0-based page indices currently selected in the Pages sidebar (empty if none).
    std::vector<size_t> getSelectedPages() const;

    Control* getControl();

    /**
     * Temporary disable Sidebar (e.g. while saving)
     */
    void setTmpDisabled(bool disabled);

    /// Opens the tab, as the user does. Nothing happens if there is none with this id
    void selectTab(std::string_view id);
    /// Gives the keyboard to the contents of the open tab
    void focusTab();
    /// Whether this tab is the open one and on screen
    bool isShowing(std::string_view id) const;

public:
    // DocumentListener interface
    void documentChanged(DocumentChangeType type) override;

private:
    struct Tab {
        std::string id;
        bool staysOpen;  ///< See SidebarTab
        std::unique_ptr<AbstractSidebarPage> page;
    };

    // SidebarTabListener interface
    void tabAdded(const SidebarTab& tab) override;
    void tabRemoved(const SidebarTab& tab) override;

    /// Makes the button and the contents
    /// @return the new tab. Valid until there is another one
    Tab& insertTab(const SidebarTab& tab);
    Tab* findTab(std::string_view id);

    /**
     * Show/hide tabs based on whether they have content, and select one which has some: the current one if
     * keepSelection is set and it still has. Otherwise the panel which the user left open, or else the first one.
     */
    void updateVisibleTabs(bool keepSelection);

    /// Shows its contents and hides all others. nullptr: hides all
    void showTab(const Tab* tab);

private:
    Control* control = nullptr;

    SidebarTabs& registry;

    /// In the order of the registry
    std::vector<Tab> tabs;

    /// The buttons of the tabs, in `rowBox`
    std::unique_ptr<xoj::sidebar::TabRow> tabRow;
    GtkWidget* rowBox = nullptr;

    /// Has the contents of all tabs
    GtkBox* contents = nullptr;

    /**
     * The close button of the sidebar
     */
    GtkWidget* buttonCloseSidebar = nullptr;

    /// The id of the open tab. Empty: there is none with content
    std::string openTab;

    bool tmpDisabled = false;

    xoj::util::GSourceURef layoutIdle;
    xoj::util::Registration settingsSubscription;
    xoj::util::Registration tabsSubscription;
};
