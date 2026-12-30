#include "SidebarPreviewBase.h"

#include <cstdlib>       // for abs, size_t
#include <shared_mutex>  // for shared_lock

#include <glib-object.h>  // for g_object_ref, G_CALLBACK, g_sig...
#include <glib.h>         // for g_idle_add

#include "control/Control.h"   // for Control
#include "control/PdfCache.h"  // for PdfCache
#include "gui/Builder.h"       // for Builder
#include "gui/MainWindow.h"    // for MainWindow
#include "model/Document.h"    // for Document
#include "util/Util.h"         // for npos
#include "util/glib_casts.h"   // for wrap_for_once_v

#include "SidebarPreviewBaseEntry.h"  // for SidebarPreviewBaseEntry

constexpr auto XML_FILE = "sidebar.ui";

SidebarPreviewBase::SidebarPreviewBase(Control* control, const Menus& menus, const char* toolbarId):
        AbstractSidebarPage(control),
        commandSection(control->getCommands(), menus.commands),
        scrollableBox(gtk_scrolled_window_new(), xoj::util::adopt),
        mainBox(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), xoj::util::adopt) {
    gtk_box_append(GTK_BOX(mainBox.get()), scrollableBox.get());
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrollableBox.get()), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scrollableBox.get(), true);
    gtk_widget_add_css_class(scrollableBox.get(), "sidebar-scroller");

    Document* doc = this->control->getDocument();
    doc->lock_shared();
    if (doc->getPdfPageCount() != 0) {
        this->cache = std::make_shared<PdfCache>(doc->getPdfDocument(), control->getSettings());
        this->cache->setMinimumRenderZoom(0.05);
    }
    doc->unlock_shared();

    registerListener(this->control);
    this->control->addChangedDocumentListener(this);

    auto* adj = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(scrollableBox.get()));
    this->adjPageSizeSignalId = g_signal_connect(
            adj, "notify::page-size", G_CALLBACK(+[](GObject* adj, GParamSpec*, gpointer d) {
                static_cast<SidebarPreviewBase*>(d)->newWidth(gtk_adjustment_get_page_size(GTK_ADJUSTMENT(adj)));
            }),
            this);
    this->mapSignalId = g_signal_connect(scrollableBox.get(), "map", G_CALLBACK(onMapped), this);

    Builder builder(control->getGladeSearchPath(), XML_FILE);
    GMenuModel* menu = G_MENU_MODEL(builder.getObject(menus.context));
    contextMenu.reset(GTK_POPOVER_MENU(gtk_popover_menu_new_from_model(menu)), xoj::util::adopt);
    gtk_popover_set_has_arrow(GTK_POPOVER(contextMenu.get()), FALSE);
    gtk_widget_set_parent(GTK_WIDGET(contextMenu.get()), mainBox.get());
    // What deletes stays last
    commandSection.insertInto(contextMenu.get(), g_menu_model_get_n_items(menu) - 1);
    auto* more = GTK_MENU_BUTTON(builder.getObject(menus.moreButton));
    commandSection.insertInto(GTK_POPOVER_MENU(gtk_menu_button_get_popover(more)), -1);

    gtk_box_append(GTK_BOX(mainBox.get()), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    this->toolbarWidget = builder.get(toolbarId);
    gtk_box_append(GTK_BOX(mainBox.get()), this->toolbarWidget);
}

SidebarPreviewBase::~SidebarPreviewBase() {
    this->scrollIdle.cancel();
    if (this->scrollableBox) {
        if (this->mapSignalId != 0) {
            g_signal_handler_disconnect(this->scrollableBox.get(), this->mapSignalId);
            this->mapSignalId = 0;
        }
        if (this->adjPageSizeSignalId != 0) {
            if (auto* adj = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(this->scrollableBox.get()))) {
                g_signal_handler_disconnect(adj, this->adjPageSizeSignalId);
            }
            this->adjPageSizeSignalId = 0;
        }
    }
    this->control->removeChangedDocumentListener(this);
    if (this->contextMenu) {
        gtk_widget_unparent(GTK_WIDGET(this->contextMenu.get()));
    }
}

void SidebarPreviewBase::enableSidebar() {
    if (!this->enabled) {
        enabled = true;
        layout();
    }
}

void SidebarPreviewBase::disableSidebar() { enabled = false; }

void SidebarPreviewBase::newWidth(double width) {
    static constexpr double TRIGGER = 20.;

    if (std::abs(lastWidth - width) > TRIGGER) {
        this->layout();
        lastWidth = width;
    }
}

auto SidebarPreviewBase::getZoom() const -> double { return this->zoom; }

auto SidebarPreviewBase::getCache() -> std::shared_ptr<PdfCache> { return this->cache; }

auto SidebarPreviewBase::isDisplayed() const -> bool {
    const MainWindow* win = this->control->getWindow();
    return this->enabled && win && win->isSidebarShown() && this->scrollableBox &&
           gtk_widget_get_mapped(this->scrollableBox.get());
}

void SidebarPreviewBase::layout() {
    if (enabled) {
        if (this->pendingScrollToSelected && this->isDisplayed() && !this->scrollIdle) {
            this->scrollRetryUsed = false;
            this->scrollIdle = g_idle_add(xoj::util::wrap_for_once_v<scrollToPreviewCallback>, this);
        }
    }
}

auto SidebarPreviewBase::hasData() -> bool { return true; }

auto SidebarPreviewBase::getWidget() -> GtkWidget* { return this->mainBox.get(); }

void SidebarPreviewBase::documentChanged(DocumentChangeType type) {
    if (type == DOCUMENT_CHANGE_PDF_UPDATED) {
        Document* doc = control->getDocument();
        std::shared_lock lock(*doc);
        if (this->cache) {
            this->cache->setDocument(doc->getPdfDocument());
        } else {
            this->cache = std::make_shared<PdfCache>(doc->getPdfDocument(), control->getSettings());
            this->cache->setMinimumRenderZoom(0.05);
        }
        return;
    }
    if (type == DOCUMENT_CHANGE_COMPLETE || type == DOCUMENT_CHANGE_CLEARED) {
        this->pendingScrollToSelected = false;
        this->scrollRetryUsed = false;
        this->scrollIdle.cancel();
        this->cache.reset();

        Document* doc = control->getDocument();
        doc->lock_shared();
        if (doc->getPdfPageCount() != 0) {
            this->cache = std::make_shared<PdfCache>(doc->getPdfDocument(), control->getSettings());
            this->cache->setMinimumRenderZoom(0.05);
        }
        doc->unlock_shared();
        updatePreviews();
    }
}

void SidebarPreviewBase::onMapped(GtkWidget*, SidebarPreviewBase* self) { self->catchUp(); }

// Showing the sidebar again maps nothing before libadwaita 1.6
void SidebarPreviewBase::sidebarShownChanged() {
    if (this->isDisplayed()) {
        this->catchUp();
    }
}

void SidebarPreviewBase::lookChanged() {
    for (auto& preview: this->previews) {
        preview->repaint();  // Now, or when the sidebar is shown
    }
}

void SidebarPreviewBase::catchUp() {
    if (this->pendingScrollToSelected && !this->scrollIdle) {
        this->scrollRetryUsed = false;
        this->scrollIdle = g_idle_add(xoj::util::wrap_for_once_v<scrollToPreviewCallback>, this);
    }
    for (auto& preview: this->previews) {
        preview->repaintIfDirty();
    }
}

void SidebarPreviewBase::requestScrollToPreview() {
    this->scrollIdle.cancel();
    this->pendingScrollToSelected = true;
    this->scrollRetryUsed = false;
    tryScrollToPreview();
}

auto SidebarPreviewBase::scrollToPreviewCallback(SidebarPreviewBase* sidebar) -> bool {
    sidebar->scrollIdle.consume();
    return sidebar->tryScrollToPreview();
}

auto SidebarPreviewBase::tryScrollToPreview() -> bool {
    if (!this->enabled) {
        this->pendingScrollToSelected = false;
        this->scrollRetryUsed = false;
        return false;
    }

    MainWindow* win = this->control->getWindow();
    if (win == nullptr) {
        return false;
    }

    if (!this->isDisplayed()) {
        this->pendingScrollToSelected = this->selectedEntry != npos && this->selectedEntry < this->previews.size();
        this->scrollRetryUsed = false;
        return false;
    }

    if (this->selectedEntry != npos && this->selectedEntry < this->previews.size()) {
        auto& p = this->previews[this->selectedEntry];

        // scroll to preview
        GtkAdjustment* vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(this->scrollableBox.get()));
        GtkWidget* widget = p->getWidget();
        if (!gtk_widget_get_mapped(widget)) {
            this->pendingScrollToSelected = true;
            return false;
        }

        GtkWidget* scrollChild = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(this->scrollableBox.get()));
        graphene_rect_t bounds;
        if (!scrollChild || !gtk_widget_compute_bounds(widget, scrollChild, &bounds)) {
            this->pendingScrollToSelected = true;
            if (!this->scrollRetryUsed) {
                this->scrollRetryUsed = true;
                this->scrollIdle = g_idle_add(xoj::util::wrap_for_once_v<scrollToPreviewCallback>, this);
            }
            return false;
        }

        this->pendingScrollToSelected = false;
        this->scrollRetryUsed = false;
        gtk_adjustment_clamp_page(vadj, bounds.origin.y, bounds.origin.y + bounds.size.height);
    } else {
        this->pendingScrollToSelected = false;
        this->scrollRetryUsed = false;
    }
    return false;
}

void SidebarPreviewBase::pageDeleted(size_t page) {}

void SidebarPreviewBase::pageInserted(size_t number, const PageRef& page) {}

void SidebarPreviewBase::openPreviewContextMenu(GtkWidget* sourceWidget, double x, double y) {
    graphene_point_t srcPt{static_cast<float>(x), static_cast<float>(y)};
    graphene_point_t dstPt{0.0f, 0.0f};
    if (sourceWidget && gtk_widget_compute_point(sourceWidget, mainBox.get(), &srcPt, &dstPt)) {
        GdkRectangle rect{static_cast<int>(dstPt.x), static_cast<int>(dstPt.y), 1, 1};
        gtk_popover_set_pointing_to(GTK_POPOVER(contextMenu.get()), &rect);
    }
    gtk_popover_popup(GTK_POPOVER(contextMenu.get()));
}
