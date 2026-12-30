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
#include "util/GtkUtil.h"                            // for setAccessibleLabel
#include "util/glib_casts.h"                         // for closure_notify_cb

/// The icon theme draws its icons in colour, with more detail than the 16 px symbols of the other buttons
static constexpr int TAB_ICON_SIZE = 20;

Sidebar::Sidebar(GladeGui* gui, Control* control, SidebarTabs& registry): control(control), registry(registry) {
    this->tbSelectTab = GTK_BOX(gui->get("bxSidebarTopActions"));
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
    GtkWidget* button = gtk_toggle_button_new();
    GtkWidget* icon = gtk_image_new_from_icon_name(tab.icon.c_str());
    gtk_image_set_pixel_size(GTK_IMAGE(icon), TAB_ICON_SIZE);
    gtk_button_set_child(GTK_BUTTON(button), icon);
    struct Click {
        Sidebar* sidebar;
        std::string id;
    };
    g_signal_connect_data(button, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                              const auto* click = static_cast<Click*>(d);
                              click->sidebar->buttonClicked(click->id);
                          }),
                          new Click{this, tab.id}, xoj::util::closure_notify_cb<Click>, GConnectFlags(0));
    gtk_widget_set_tooltip_text(button, tab.name.c_str());
    xoj::util::gtk::setAccessibleLabel(button, tab.name.c_str());

    const auto& all = this->registry.getTabs();
    const auto place = std::find_if(all.begin(), all.end(), [&](const auto& t) { return t->id == tab.id; });
    const auto at = this->tabs.begin() + (place - all.begin());
    gtk_box_insert_child_after(this->tbSelectTab, button, at == this->tabs.begin() ? nullptr : (at - 1)->button);

    gtk_widget_set_vexpand(page->getWidget(), true);
    gtk_box_append(this->contents, page->getWidget());
    return *this->tabs.insert(at, {tab.id, std::move(page), button});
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
    updateVisibleTabs(true);
}

void Sidebar::tabRemoved(const SidebarTab& tab) {
    const auto it = std::find_if(this->tabs.begin(), this->tabs.end(), [&](const Tab& t) { return t.id == tab.id; });
    const Tab gone = std::move(*it);
    this->tabs.erase(it);

    GtkWidget* widget = gone.page->getWidget();
    GtkWidget* focus = gtk_root_get_focus(gtk_widget_get_root(widget));
    if (focus && (focus == gone.button || focus == widget || gtk_widget_is_ancestor(focus, widget))) {
        gtk_widget_grab_focus(this->control->getWindow()->getXournal()->getWidget());
    }
    updateVisibleTabs(true);
    gtk_box_remove(this->tbSelectTab, gone.button);
    gtk_box_remove(this->contents, widget);
}

void Sidebar::buttonClicked(const std::string& id) {
    if (id != this->openTab) {
        selectTab(id);
    } else {
        // The open one stays pressed in
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(findTab(id)->button), true);
    }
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
        showTab(tab);
    }
}

void Sidebar::showTab(const Tab* shown) {
    this->openTab = shown ? shown->id : "";
    for (const Tab& tab: this->tabs) {
        const bool open = &tab == shown;
        if (!open) {
            tab.page->disableSidebar();
        }
        gtk_widget_set_visible(tab.page->getWidget(), open);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(tab.button), open);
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
        gtk_widget_set_visible(tab.button, hasData);
        if (hasData && !first) {
            first = &tab;
        }
    }
    const Tab* open = keepSelection ? findTab(this->openTab) : nullptr;
    showTab(open && open->page->hasData() ? open : first);
}

void Sidebar::setTmpDisabled(bool disabled) {
    this->tmpDisabled = disabled;
    gtk_widget_set_sensitive(this->buttonCloseSidebar, !disabled);
    gtk_widget_set_sensitive(GTK_WIDGET(this->tbSelectTab), !disabled);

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
