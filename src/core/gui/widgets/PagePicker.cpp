#include "PagePicker.h"

#include <algorithm>  // for find
#include <iterator>   // for distance
#include <utility>    // for move

#include "control/PdfCache.h"        // for PdfCache
#include "control/PdfPageDrawing.h"  // for drawWithPdf
#include "model/Document.h"          // for Document
#include "model/XojPage.h"           // for XojPage
#include "util/ElementRange.h"       // for parseSelection, format
#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/i18n.h"               // for FS, _F
#include "view/DocumentView.h"       // for DocumentView

namespace {
constexpr auto UI_FILE = "pagePicker.ui";
constexpr xoj::popup::PageThumbnailGrid::Size MAX_THUMBNAIL = {104, 132};
/// For pages of unknown size
constexpr xoj::popup::PageThumbnailGrid::Size DEFAULT_PAGE_SIZE = {595, 842};

std::vector<xoj::popup::PageThumbnailGrid::Size> getPageSizes(Document* doc, size_t pageCount) {
    std::vector<xoj::popup::PageThumbnailGrid::Size> sizes(pageCount, DEFAULT_PAGE_SIZE);
    if (doc) {
        doc->lock_shared();
        for (size_t i = 0; i < pageCount && i < doc->getPageCount(); ++i) {
            if (auto page = doc->getPage(i)) {
                sizes[i] = {page->getWidth(), page->getHeight()};
            }
        }
        doc->unlock_shared();
    }
    return sizes;
}

/// Renders the pages of the document for the thumbnails. To be called in the thread that renders.
xoj::popup::PageThumbnailGrid::Renderer makeRenderer(Document* doc, Settings* settings) {
    std::shared_ptr<PdfCache> cache;
    doc->lock_shared();
    if (doc->getPdfPageCount() > 0) {
        cache = std::make_shared<PdfCache>(doc->getPdfDocument(), settings);
        cache->setMinimumRenderZoom(0.05);
    }
    doc->unlock_shared();

    return [doc, cache](size_t n, cairo_t* cr, xoj::util::LeavableThread::Owner& owner) {
        const auto page = [&]() -> ConstPageRef { return n < doc->getPageCount() ? doc->getPage(n) : nullptr; };
        xoj::view::PdfPart pdf;
        DocumentView view;
        // A thumbnail which is not drawn stays empty: nobody edits the pages as long as the dialog is open
        (void)xoj::drawWithPdf(
                *doc, cache, pdf,
                [&] {
                    const auto p = page();
                    return p ? xoj::view::PdfPartRequest::of(*p, cr) : std::nullopt;
                },
                [&] {
                    if (const auto p = page()) {
                        view.drawPage(p, cr, true, xoj::view::backgroundWithPdf(pdf));
                    }
                },
                [&owner](const std::function<void()>& work) { return owner.workWithout(work); });
    };
}
}  // namespace

using namespace xoj::popup;

PageChoice PageChoice::ofSelection(const std::vector<bool>& selection) {
    return {Scope::RANGE, ElementRange::format(selection)};
}

PageChoice PageChoice::ofPages(const std::vector<size_t>& pages, size_t pageCount) {
    std::vector<bool> selection(pageCount, false);
    for (size_t p: pages) {
        if (p < pageCount) {
            selection[p] = true;
        }
    }
    return ofSelection(selection);
}

PagePicker::PagePicker(GladeSearchpath* gladeSearchPath, Document* doc, Settings* settings, size_t pageCount,
                       std::optional<size_t> currentPage, std::function<void()> picked):
        builder(gladeSearchPath, UI_FILE),
        pane(builder.get("exportPagePickerPane")),
        currentPage(currentPage && *currentPage < pageCount ? currentPage : std::nullopt),
        picked(std::move(picked)) {
    gtk_widget_set_name(pane, "exportPagePickerPane");
    gtk_widget_set_name(builder.get("exportFlowBox"), "exportFlowBox");

    PageThumbnailGrid::RendererFactory renderer;
    if (doc) {
        renderer = [doc, settings] { return makeRenderer(doc, settings); };
    }
    GtkFlowBox* flowBox = GTK_FLOW_BOX(builder.get("exportFlowBox"));
    this->grid = std::make_unique<PageThumbnailGrid>(
            flowBox, getPageSizes(doc, pageCount), MAX_THUMBNAIL, std::move(renderer),
            [this] { pick(PageChoice::ofSelection(this->grid->getSelection())); });

    if (this->currentPage) {
        GtkFlowBoxChild* child = gtk_flow_box_get_child_at_index(flowBox, static_cast<int>(*this->currentPage));
        const std::string tooltip = FS(_F("Page {1} (Current page)") % (*this->currentPage + 1));
        gtk_widget_set_tooltip_text(GTK_WIDGET(child), tooltip.c_str());
    }

    // "All pages" rather than a range listing them all
    g_signal_connect_swapped(builder.get("btExportSelectAll"), "clicked",
                             G_CALLBACK(+[](PagePicker* self) { self->pick({PageChoice::Scope::ALL}); }), this);
    g_signal_connect_swapped(builder.get("btExportSelectNone"), "clicked",
                             G_CALLBACK(+[](PagePicker* self) { self->grid->selectNone(); }), this);
    g_signal_connect_swapped(builder.get("btExportSelectInvert"), "clicked",
                             G_CALLBACK(+[](PagePicker* self) { self->grid->invertSelection(); }), this);
}

void PagePicker::setChoice(PageChoice newChoice) {
    this->choice = std::move(newChoice);

    const size_t pageCount = getSelection().size();
    std::optional<std::vector<bool>> selection;
    switch (this->choice.scope) {
        case PageChoice::Scope::ALL:
            selection.emplace(pageCount, true);
            break;
        case PageChoice::Scope::CURRENT:
            selection.emplace(pageCount, false);
            if (this->currentPage) {
                (*selection)[*this->currentPage] = true;
            }
            break;
        case PageChoice::Scope::RANGE:
            selection = ElementRange::parseSelection(this->choice.range, pageCount);
            break;
    }
    this->readable = selection.has_value();
    if (selection) {
        this->grid->setSelection(std::move(*selection));
    }
}

void PagePicker::pick(PageChoice newChoice) {
    setChoice(std::move(newChoice));
    this->picked();
}

bool PagePicker::isValid() const { return this->readable && getSelectedCount() > 0; }

void PagePicker::setSummary(const std::string& text) {
    gtk_label_set_text(GTK_LABEL(builder.get("lblPickerCount")), text.c_str());
}

void PagePicker::scrollToSelection() {
    const auto& selection = getSelection();
    const auto first = std::find(selection.begin(), selection.end(), true);
    if (first != selection.end()) {
        this->grid->scrollTo(static_cast<size_t>(std::distance(selection.begin(), first)));
    }
}
