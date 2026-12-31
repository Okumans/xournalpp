#include "PdfPagesDialog.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include <glib-object.h>

#include "gui/dialog/backgroundSelect/BackgroundSelectDialogBase.h"
#include "model/Document.h"
#include "model/PageRef.h"
#include "model/PageType.h"
#include "model/XojPage.h"
#include "pdf/base/XojPdfPage.h"
#include "util/Util.h"  // for npos
#include "util/i18n.h"  // for _, FS, _F

class GladeSearchpath;
class Settings;

namespace {
constexpr xoj::popup::PageThumbnailGrid::Size MAX_THUMBNAIL = {132, 168};
}

PdfPagesDialog::PdfPagesDialog(GladeSearchpath* gladeSearchPath, Document* doc, Settings* settings,
                               std::function<void(size_t)> callback):
        BackgroundSelectDialogBase(gladeSearchPath, doc, settings, _("Select PDF Page")),
        callback(std::move(callback)) {
    std::vector<XojPdfPageSPtr> pages;
    std::vector<xoj::popup::PageThumbnailGrid::Size> sizes;

    doc->lock_shared();
    for (size_t i = 0; i < doc->getPdfPageCount(); i++) {
        XojPdfPageSPtr p = doc->getPdfPage(i);
        sizes.push_back({p->getWidth(), p->getHeight()});
        pages.push_back(std::move(p));
    }

    this->used.assign(pages.size(), false);
    for (size_t i = 0; i < doc->getPageCount(); i++) {
        PageRef p = doc->getPage(i);
        if (p->getBackgroundType().isPdfPage() && p->getPdfPageNr() < this->used.size()) {
            this->used[p->getPdfPageNr()] = true;
        }
    }
    const auto unused = static_cast<size_t>(std::count(this->used.begin(), this->used.end(), false));
    const size_t usedCount = this->used.size() - unused;
    doc->unlock_shared();

    gtk_widget_add_css_class(GTK_WIDGET(flowBox), "pdf-picker-grid");
    this->grid = std::make_unique<xoj::popup::PageThumbnailGrid>(
            flowBox, sizes, MAX_THUMBNAIL,
            // PDF pages may be rendered from any thread: they share a mutex with their document
            [pages = std::move(pages)]() -> xoj::popup::PageThumbnailGrid::Renderer {
                return [pages](size_t n, cairo_t* cr, xoj::util::LeavableThread::Owner& owner) {
                    // If the grid is gone, its state ends the thread
                    (void)owner.workWithout([&] { pages[n]->render(cr); });
                };
            },
            [] {});
    for (size_t i = 0; i < this->used.size(); i++) {
        if (this->used[i]) {
            this->grid->setNote(i, _("Already used"));
        }
    }

    // Only offered when it makes a difference
    if (usedCount > 0) {
        GtkWidget* list = gtk_list_box_new();
        gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
        gtk_widget_add_css_class(list, "boxed-list");
        GtkWidget* row = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), _("Only show unused pages"));
        if (unused == 0) {
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), _("Every page is already in use"));
            gtk_widget_set_sensitive(row, false);
        } else if (unused == 1) {
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), _("One page is not used yet"));
        } else {
            const std::string unusedSubtitle = FS(_F("{1} pages are not used yet") % unused);
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), unusedSubtitle.c_str());
        }
        gtk_list_box_append(GTK_LIST_BOX(list), row);
        gtk_box_append(optionsBox, list);

        g_signal_connect(row, "notify::active", G_CALLBACK(+[](GObject* row, GParamSpec*, gpointer d) {
                             auto* self = static_cast<PdfPagesDialog*>(d);
                             self->hideUsed = adw_switch_row_get_active(ADW_SWITCH_ROW(row));
                             self->refilter();
                             self->grid->refresh();
                         }),
                         this);
    }

    setEmptyState("document-open-symbolic", _("No pages to show"), _("Every page of the PDF is already in use."));

    g_signal_connect_swapped(okButton, "clicked", G_CALLBACK(+[](PdfPagesDialog* self) {
                                 if (self->selected < self->getEntryCount()) {
                                     self->callback(self->selected);
                                 }
                                 gtk_window_close(self->window.get());
                             }),
                             this);

    populate();

    // Most likely the page to take is one that is not a background yet
    if (const auto first = std::find(this->used.begin(), this->used.end(), false); first != this->used.end()) {
        selectAndFocus(static_cast<size_t>(std::distance(this->used.begin(), first)));
    }
}

PdfPagesDialog::~PdfPagesDialog() {
    // The grid removes its cards next: the base must not follow that selection into a window which is gone
    g_signal_handlers_disconnect_by_data(flowBox, static_cast<BackgroundSelectDialogBase*>(this));
}

auto PdfPagesDialog::getEntryCount() const -> size_t { return this->used.size(); }

auto PdfPagesDialog::getEntryWidget(size_t index) const -> GtkWidget* { return this->grid->getCard(index); }

auto PdfPagesDialog::isEntryVisible(size_t index) const -> bool { return !(hideUsed && used[index]); }
