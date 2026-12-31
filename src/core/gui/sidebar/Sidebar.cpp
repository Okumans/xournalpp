#include "Sidebar.h"

#include <algorithm>  // for find_if
#include <utility>    // for move

#include <config-features.h>
#include <gdk/gdk.h>      // for gdk_display_get...
#include <glib-object.h>  // for G_CALLBACK, g_s...
#include <gtk/gtk.h>      // for gtk_toggle_tool_button_new...

#include "control/Control.h"                         // for Control
#include "control/settings/Settings.h"               // for Settings
#include "gui/GladeGui.h"                            // for GladeGui
#include "gui/MainWindow.h"                          // for MainWindow
#include "gui/XournalView.h"                         // for XournalView
#include "gui/sidebar/AbstractSidebarPage.h"         // for AbstractSidebar...
#include "model/Document.h"                          // for Document
#include "model/XojPage.h"                           // for XojPage
#include "pdf/base/XojPdfPage.h"                     // for XojPdfPageSPtr
#include "util/Util.h"                               // for npos

Sidebar::Sidebar(GladeGui* gui, Control* control, SidebarTabs& registry): control(control), registry(registry) {
    this->rowBox = gui->get("bxSidebarTopActions");
    this->tabRow = std::make_unique<xoj::sidebar::TabRow>(GTK_BOX(this->rowBox),
                                                          [this](const std::string& id) { selectTab(id); });
    this->contents = GTK_BOX(gui->get("sidebarContents"));
    this->buttonCloseSidebar = gui->get("buttonCloseSidebar");

    for (const auto& tab: registry.getTabs()) {
        insertTab(*tab);
    }
    updateVisibleTabs(false);
    this->tabsSubscription = registry.listen(*this);

    // After the pages: whether they have content is up to date when it comes to the sidebar
    registerListener(control);

    this->settingsSubscription = control->getSettings()->onChange(SettingsGroup::SidebarLook, [this](SettingsGroup) {
        for (const Tab& tab: this->tabs) {
            tab.page->lookChanged();
        }
        layout();
    });
}

auto Sidebar::insertTab(const SidebarTab& tab) -> Tab& {
    auto page = tab.makePage();
    const auto& all = this->registry.getTabs();
    const auto place = std::find_if(all.begin(), all.end(), [&](const auto& t) { return t->id == tab.id; });
    const auto at = this->tabs.begin() + (place - all.begin());
    this->tabRow->insert(static_cast<size_t>(place - all.begin()), tab.id, tab.name, tab.icon);

    gtk_widget_set_vexpand(page->getWidget(), true);
    gtk_box_append(this->contents, page->getWidget());
    return *this->tabs.insert(at, {tab.id, tab.staysOpen, std::move(page)});
}

auto Sidebar::findTab(std::string_view id) -> Tab* {
    const auto it = std::find_if(this->tabs.begin(), this->tabs.end(), [&](const Tab& t) { return t.id == id; });
    return it == this->tabs.end() ? nullptr : &*it;
}

void Sidebar::tabAdded(const SidebarTab& tab) {
    AbstractSidebarPage& page = *insertTab(tab).page;
    page.setTmpDisabled(this->tmpDisabled);

    // The page is told what the others know, as after opening a document
    page.documentChanged(DOCUMENT_CHANGE_COMPLETE);
    if (const PageRef current = this->control->getCurrentPage()) {
        page.pageSelected(this->control->getCurrentPageNo());
        page.selectPageNr(this->control->getCurrentPageNo(),
                          current->getBackgroundType().isPdfPage() ? current->getPdfPageNr() : npos);
    }

    // Still after the pages
    unregisterListener();
    registerListener(this->control);
    if (tab.id == this->control->getSettings()->getOpenSidebarPanel()) {
        this->openTab = tab.id;  // It was open when it went away, or at the last end of the program
    }
    updateVisibleTabs(true);
}

void Sidebar::tabRemoved(const SidebarTab& tab) {
    const auto it = std::find_if(this->tabs.begin(), this->tabs.end(), [&](const Tab& t) { return t.id == tab.id; });
    const Tab gone = std::move(*it);
    this->tabs.erase(it);

    GtkWidget* widget = gone.page->getWidget();
    GtkWidget* focus = gtk_root_get_focus(gtk_widget_get_root(widget));
    if (focus &&
        (focus == this->tabRow->getButton(gone.id) || focus == widget || gtk_widget_is_ancestor(focus, widget))) {
        gtk_widget_grab_focus(this->control->getWindow()->getXournal()->getWidget());
    }
    updateVisibleTabs(true);
    this->tabRow->remove(gone.id);
    gtk_box_remove(this->contents, widget);
}

Sidebar::~Sidebar() = default;

void Sidebar::selectPageNr(size_t page, size_t pdfPage) {
    for (const Tab& tab: this->tabs) {
        tab.page->selectPageNr(page, pdfPage);
    }
}

auto Sidebar::getSelectedPages() const -> std::vector<size_t> {
    for (const Tab& tab: this->tabs) {
        if (auto pages = tab.page->getSelectedPages(); !pages.empty()) {
            return pages;
        }
    }
    return {};
}

void Sidebar::selectTab(std::string_view id) {
    if (const Tab* tab = findTab(id)) {
        this->control->getSettings()->setOpenSidebarPanel(tab->staysOpen ? tab->id : "");
        showTab(tab);
    }
}

void Sidebar::focusTab() {
    if (const Tab* tab = findTab(this->openTab)) {
        gtk_widget_child_focus(tab->page->getWidget(), GTK_DIR_TAB_FORWARD);
    }
}

bool Sidebar::isShowing(std::string_view id) const {
    if (id != this->openTab) {
        return false;
    }
    return std::any_of(this->tabs.begin(), this->tabs.end(),
                       [&](const Tab& t) { return t.id == id && gtk_widget_get_mapped(t.page->getWidget()); });
}

void Sidebar::showTab(const Tab* shown) {
    this->openTab = shown ? shown->id : "";
    this->tabRow->setOpen(this->openTab);
    for (const Tab& tab: this->tabs) {
        const bool open = &tab == shown;
        if (!open) {
            tab.page->disableSidebar();
        }
        gtk_widget_set_visible(tab.page->getWidget(), open);
        if (open) {
            tab.page->enableSidebar();
        }
    }
    if (shown) {
        this->layoutIdle = g_idle_add(
                [](gpointer data) -> gboolean {
                    auto* sidebar = static_cast<Sidebar*>(data);
                    sidebar->layoutIdle.consume();
                    sidebar->layout();
                    return G_SOURCE_REMOVE;
                },
                this);
    } else {
        this->layoutIdle.cancel();
    }
}

void Sidebar::updateVisibleTabs(bool keepSelection) {
    const Tab* first = nullptr;
    for (const Tab& tab: this->tabs) {
        const bool hasData = tab.page->hasData();
        this->tabRow->setAvailable(tab.id, hasData);
        if (hasData && !first) {
            first = &tab;
        }
    }
    // Which tab the program opens is not noted in the settings: the panel comes back until the user chooses another tab
    const Tab* open = findTab(keepSelection ? this->openTab : this->control->getSettings()->getOpenSidebarPanel());
    showTab(open && open->page->hasData() ? open : first);
}

void Sidebar::setTmpDisabled(bool disabled) {
    this->tmpDisabled = disabled;
    gtk_widget_set_sensitive(this->buttonCloseSidebar, !disabled);
    gtk_widget_set_sensitive(this->rowBox, !disabled);
    if (disabled) {
        this->tabRow->closeMenu();
    }

    for (const Tab& tab: this->tabs) {
        tab.page->setTmpDisabled(disabled);
    }
}

auto Sidebar::getControl() -> Control* { return this->control; }

void Sidebar::documentChanged(DocumentChangeType type) {
    if (type == DOCUMENT_CHANGE_CLEARED || type == DOCUMENT_CHANGE_COMPLETE || type == DOCUMENT_CHANGE_PDF_BOOKMARKS ||
        type == DOCUMENT_CHANGE_PDF_UPDATED) {
        // CLEARED and COMPLETE bring another document; the other changes are edits of the one at hand
        updateVisibleTabs(type != DOCUMENT_CHANGE_CLEARED && type != DOCUMENT_CHANGE_COMPLETE);
    }
}

void Sidebar::shownChanged() {
    for (const Tab& tab: this->tabs) {
        tab.page->sidebarShownChanged();
    }
}

void Sidebar::layout() {
    for (const Tab& tab: this->tabs) {
        tab.page->layout();
    }
}
