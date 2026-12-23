#include "ExportDialog.h"

#include <algorithm>  // for max, min
#include <memory>     // for make_shared, make_unique
#include <string>     // for string
#include <utility>    // for move
#include <vector>     // for vector

#include <glib-object.h>  // for G_CALLBACK, g_signal_connect

#include "control/PdfCache.h"
#include "control/exportformat/ExportFormatRegistry.h"
#include "control/jobs/ExportParameters.h"
#include "gui/Builder.h"
#include "model/Document.h"
#include "model/XojPage.h"
#include "util/ElementRange.h"  // for parse, parseSelection, format, PageRangeVector
#include "util/PlaceholderString.h"
#include "util/Util.h"
#include "util/i18n.h"
#include "util/raii/GObjectSPtr.h"
#include "view/DocumentView.h"

class GladeSearchpath;

namespace {
constexpr auto UI_FILE = "exportSettings.ui";
constexpr auto UI_DIALOG_NAME = "exportDialog";
constexpr xoj::popup::PageThumbnailGrid::Size MAX_THUMBNAIL = {104, 132};
/// For pages of unknown size
constexpr xoj::popup::PageThumbnailGrid::Size DEFAULT_PAGE_SIZE = {595, 842};

/// Renders the pages of the document for the thumbnails. To be called in the thread that renders.
xoj::popup::PageThumbnailGrid::Renderer makeRenderer(Document* doc, Settings* settings) {
    std::shared_ptr<PdfCache> cache;
    doc->lock_shared();
    if (doc->getPdfPageCount() > 0) {
        cache = std::make_shared<PdfCache>(doc->getPdfDocument(), settings);
        cache->setMinimumRenderZoom(0.05);
    }
    doc->unlock_shared();

    auto view = std::make_shared<DocumentView>();
    view->setPdfCache(cache.get());

    return [doc, cache, view](size_t n, cairo_t* cr) {
        doc->lock_shared();
        if (n < doc->getPageCount()) {
            if (ConstPageRef page = doc->getPage(n)) {
                view->drawPage(page, cr, true);
            }
        }
        doc->unlock_shared();
    };
}
}  // namespace

using namespace xoj::popup;

ExportDialog::ExportDialog(GladeSearchpath* gladeSearchPath, size_t currentPage, size_t pageCount,
                           bool hasPdfBackground, std::function<void(std::unique_ptr<ExportParameters>)> callbackFun,
                           Document* doc, Settings* settings, std::optional<std::vector<size_t>> initialSelectedPages,
                           const xoj::exporting::ExportFormatRegistry* formats):
        currentPage(currentPage),
        pageCount(pageCount),
        hasPdfBackground(hasPdfBackground),
        doc(doc),
        settings(settings),
        formats(formats ? *formats : xoj::exporting::ExportFormatRegistry::builtin()),
        builder(gladeSearchPath, UI_FILE),
        callbackFun(std::move(callbackFun)) {
    window.reset(GTK_WINDOW(builder.get(UI_DIALOG_NAME)));
    gtk_widget_set_name(builder.get("exportPagePickerPane"), "exportPagePickerPane");
    gtk_widget_set_name(builder.get("exportFlowBox"), "exportFlowBox");

    const bool showPicker = this->pageCount > 1;
    gtk_widget_set_visible(builder.get("exportPickerSeparator"), showPicker);
    gtk_widget_set_visible(builder.get("exportPagePickerPane"), showPicker);
    if (!showPicker) {
        // Nothing to choose from
        gtk_widget_set_visible(builder.get("groupPages"), false);
        gtk_widget_set_hexpand(builder.get("settingsScroll"), true);
        gtk_window_set_default_size(window.get(), 500, 520);
    }

    const std::string allPagesSubtitle = FS(_F("Pages 1 to {1}") % pageCount);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(builder.get("rowRangeAll")), allPagesSubtitle.c_str());
    const std::string currentPageSubtitle = FS(_F("Page {1}") % currentPage);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(builder.get("rowRangeCurrent")), currentPageSubtitle.c_str());

    gtk_accessible_update_relation(GTK_ACCESSIBLE(builder.get("txtPages")), GTK_ACCESSIBLE_RELATION_DESCRIBED_BY,
                                   GTK_ACCESSIBLE(builder.get("groupPages")), nullptr, -1);

    createGrid();

    // The list of formats
    xoj::util::GObjectSPtr<GtkStringList> formatModel(gtk_string_list_new(nullptr), xoj::util::adopt);
    for (const auto& format: this->formats.getFormats()) {
        gtk_string_list_append(formatModel.get(), format->getName());
    }
    adw_combo_row_set_model(ADW_COMBO_ROW(builder.get("cbtExportFormat")), G_LIST_MODEL(formatModel.get()));

    auto visibilityCb = +[](GObject*, GParamSpec*, ExportDialog* self) {
        const auto options = self->selectedFormat().getCapabilities();
        gtk_widget_set_visible(self->builder.get("cbQuality"), options.imageQuality);
        gtk_widget_set_visible(self->builder.get("sbQualityValue"), options.imageQuality);
        gtk_widget_set_visible(self->builder.get("cbProgressiveMode"), options.progressiveLayers);
        // No need for backend selection if no pdf background is present.
        gtk_widget_set_visible(self->builder.get("cbtPdfExportBackend"), options.pdfBackend && self->hasPdfBackground);
        self->updateRange();
    };
    g_signal_connect(builder.get("cbtExportFormat"), "notify::selected", G_CALLBACK(visibilityCb), this);

    // Populate the PDF backend menu
    auto* cbt = ADW_COMBO_ROW(builder.get("cbtPdfExportBackend"));
    xoj::util::GObjectSPtr<GtkStringList> backendModel(gtk_string_list_new(nullptr), xoj::util::adopt);
    guint defaultIdx = 0;
    guint idx = 0;
    for (auto&& [id, name]: PdfExportBackend::getPrettyNamesOfAvailableBackends()) {
        pdfBackendIds.emplace_back(id);
        gtk_string_list_append(backendModel.get(), name);
        if (std::string_view(id) == PdfExportBackend::DEFAULT_ID_STRING) {
            defaultIdx = idx;
        }
        ++idx;
    }
    adw_combo_row_set_model(cbt, G_LIST_MODEL(backendModel.get()));
    adw_combo_row_set_selected(cbt, defaultIdx);

    // Radio rows: three-way sync with custom text box and thumbnail grid
    auto rangeToggled = G_CALLBACK(+[](GtkCheckButton* button, GParamSpec*, ExportDialog* self) {
        if (self->syncing || !gtk_check_button_get_active(button)) {
            return;
        }
        self->updateRange();
        if (button == GTK_CHECK_BUTTON(self->builder.get("rdRangeCurrent")) && self->currentPage >= 1) {
            self->grid->scrollTo(self->currentPage - 1);
        }
    });
    g_signal_connect(builder.get("rdRangeAll"), "notify::active", rangeToggled, this);
    g_signal_connect(builder.get("rdRangeCurrent"), "notify::active", rangeToggled, this);
    g_signal_connect(builder.get("rdRangePages"), "notify::active", rangeToggled, this);
    // Typing a range selects rdRangePages and updates thumbnails live
    g_signal_connect(builder.get("txtPages"), "changed", G_CALLBACK(+[](GtkEditable* txt, ExportDialog* self) {
                         if (self->syncing) {
                             return;
                         }
                         if (gtk_editable_get_text(txt)[0] != '\0') {
                             self->syncing = true;
                             gtk_check_button_set_active(GTK_CHECK_BUTTON(self->builder.get("rdRangePages")), true);
                             self->syncing = false;
                         }
                         self->updateRange();
                     }),
                     this);
    g_signal_connect(builder.get("cbQuality"), "notify::selected", G_CALLBACK(ExportDialog::selectQualityCriterion),
                     this);

    g_signal_connect_swapped(builder.get("btExportSelectAll"), "clicked", G_CALLBACK(+[](ExportDialog* self) {
                                 // "All pages" rather than a range listing them all
                                 self->syncing = true;
                                 gtk_check_button_set_active(GTK_CHECK_BUTTON(self->builder.get("rdRangeAll")), true);
                                 gtk_editable_set_text(GTK_EDITABLE(self->builder.get("txtPages")), "");
                                 self->syncing = false;
                                 self->updateRange();
                             }),
                             this);
    g_signal_connect_swapped(builder.get("btExportSelectNone"), "clicked",
                             G_CALLBACK(+[](PageThumbnailGrid* grid) { grid->selectNone(); }), this->grid.get());
    g_signal_connect_swapped(builder.get("btExportSelectInvert"), "clicked",
                             G_CALLBACK(+[](PageThumbnailGrid* grid) { grid->invertSelection(); }), this->grid.get());

    // Pre-seed from sidebar selection if provided
    std::optional<size_t> firstSelected;
    if (initialSelectedPages && !initialSelectedPages->empty()) {
        std::vector<bool> selection(this->pageCount, false);
        for (size_t p: *initialSelectedPages) {
            if (p < this->pageCount) {
                selection[p] = true;
                firstSelected = std::min(firstSelected.value_or(p), p);
            }
        }
        this->grid->setSelection(std::move(selection));
        showSelectionAsRange();
    }
    visibilityCb(G_OBJECT(builder.get("cbtExportFormat")), nullptr, this);
    if (firstSelected) {
        this->grid->scrollTo(*firstSelected);
    }

    g_signal_connect_swapped(builder.get("btOk"), "clicked", G_CALLBACK(ExportDialog::onSuccessCallback), this);

    // The format is the first thing to settle
    g_signal_connect_after(window.get(), "map",
                           G_CALLBACK(+[](GtkWidget*, gpointer format) { gtk_widget_grab_focus(GTK_WIDGET(format)); }),
                           builder.get("cbtExportFormat"));

    g_signal_connect_swapped(window.get(), "close-request", G_CALLBACK(+[](ExportDialog* self) {
                                 self->grid->stop();
                                 if (self->confirmed && self->parameters) {
                                     self->callbackFun(std::move(self->parameters));
                                 }
                                 return false;
                             }),
                             this);
}

void ExportDialog::createGrid() {
    std::vector<PageThumbnailGrid::Size> sizes(this->pageCount, DEFAULT_PAGE_SIZE);
    PageThumbnailGrid::RendererFactory renderer;
    if (this->doc) {
        this->doc->lock_shared();
        for (size_t i = 0; i < this->pageCount && i < this->doc->getPageCount(); ++i) {
            if (auto page = this->doc->getPage(i)) {
                sizes[i] = {page->getWidth(), page->getHeight()};
            }
        }
        this->doc->unlock_shared();
        renderer = [doc = this->doc, settings = this->settings] { return makeRenderer(doc, settings); };
    }

    GtkFlowBox* flowBox = GTK_FLOW_BOX(builder.get("exportFlowBox"));
    this->grid = std::make_unique<PageThumbnailGrid>(flowBox, sizes, MAX_THUMBNAIL, std::move(renderer), [this] {
        showSelectionAsRange();
        updateRange();
    });

    if (this->currentPage >= 1 && this->currentPage <= this->pageCount) {
        GtkFlowBoxChild* child = gtk_flow_box_get_child_at_index(flowBox, static_cast<int>(this->currentPage - 1));
        const std::string tooltip = FS(_F("Page {1} (Current page)") % this->currentPage);
        gtk_widget_set_tooltip_text(GTK_WIDGET(child), tooltip.c_str());
    }
}

const xoj::exporting::ExportFormat& ExportDialog::selectedFormat() {
    const guint row = adw_combo_row_get_selected(ADW_COMBO_ROW(builder.get("cbtExportFormat")));
    // Nothing selected can only happen with an empty list
    return *this->formats.getFormats().at(row);
}

bool ExportDialog::ignoresRanges() { return !selectedFormat().getCapabilities().pageRanges; }

void ExportDialog::showSelectionAsRange() {
    this->syncing = true;
    gtk_check_button_set_active(GTK_CHECK_BUTTON(builder.get("rdRangePages")), true);
    gtk_editable_set_text(GTK_EDITABLE(builder.get("txtPages")),
                          ElementRange::format(this->grid->getSelection()).c_str());
    this->syncing = false;
}

void ExportDialog::updateRange() {
    GtkWidget* txtPages = builder.get("txtPages");

    std::optional<std::vector<bool>> selection;
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(builder.get("rdRangePages")))) {
        selection = ElementRange::parseSelection(gtk_editable_get_text(GTK_EDITABLE(txtPages)), this->pageCount);
    } else if (gtk_check_button_get_active(GTK_CHECK_BUTTON(builder.get("rdRangeCurrent")))) {
        selection.emplace(this->pageCount, false);
        if (this->currentPage >= 1 && this->currentPage <= this->pageCount) {
            (*selection)[this->currentPage - 1] = true;
        }
    } else {
        selection.emplace(this->pageCount, true);
    }
    // A range that cannot be read leaves the thumbnails as they are
    bool valid = selection.has_value();
    if (valid) {
        this->grid->setSelection(std::move(*selection));
    }
    const size_t count = this->grid->getSelectedCount();
    valid = valid && count > 0;

    const bool allPages = ignoresRanges();
    gtk_widget_set_sensitive(builder.get("groupPages"), !allPages);
    gtk_widget_set_sensitive(builder.get("exportPagePickerPane"), !allPages);
    gtk_widget_set_sensitive(builder.get("btOk"), allPages || valid);
    if (valid || allPages) {
        gtk_widget_remove_css_class(txtPages, "error");
    } else {
        gtk_widget_add_css_class(txtPages, "error");
    }

    const std::string pickerDesc =
            allPages ? std::string(_("Exports all pages")) : FS(_F("{1} of {2} pages") % count % this->pageCount);
    gtk_label_set_text(GTK_LABEL(builder.get("lblPickerCount")), pickerDesc.c_str());
    if (!allPages) {
        if (valid) {
            gtk_widget_remove_css_class(builder.get("groupPages"), "invalid-range");
        } else {
            gtk_widget_add_css_class(builder.get("groupPages"), "invalid-range");
        }
        const std::string groupDesc = valid ? FS(_F("Pages to export: {1} of {2}") % count % this->pageCount) :
                                              std::string(_("Enter page numbers or ranges, such as 1-3 or 1,3,5-7"));
        adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(builder.get("groupPages")), groupDesc.c_str());
    }
}

void ExportDialog::selectQualityCriterion(GObject* dropDown, GParamSpec*, ExportDialog* self) {
    guint activeCriterion = adw_combo_row_get_selected(ADW_COMBO_ROW(dropDown));
    auto* quality = ADW_SPIN_ROW(self->builder.get("sbQualityValue"));
    // The spin row is named after the criterion ("Resolution", "Width", "Height") and shows its unit
    if (auto* item = GTK_STRING_OBJECT(adw_combo_row_get_selected_item(ADW_COMBO_ROW(dropDown)))) {
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(quality), gtk_string_object_get_string(item));
    }
    switch (activeCriterion) {
        case EXPORT_QUALITY_DPI:
            adw_action_row_set_subtitle(ADW_ACTION_ROW(quality), "dpi");
            adw_spin_row_set_adjustment(quality, GTK_ADJUSTMENT(self->builder.getObject("adjustmentDpi")));
            break;
        case EXPORT_QUALITY_WIDTH:
        case EXPORT_QUALITY_HEIGHT:
            adw_action_row_set_subtitle(ADW_ACTION_ROW(quality), "px");
            adw_spin_row_set_adjustment(quality, GTK_ADJUSTMENT(self->builder.getObject("adjustmentHeightWidth")));
            break;
        default:
            break;
    }
}

void ExportDialog::onSuccessCallback(ExportDialog* self) {
    // Commit a number typed in the quality field
    adw_spin_row_update(ADW_SPIN_ROW(self->builder.get("sbQualityValue")));

    self->confirmed = true;
    self->parameters = std::make_unique<ExportParameters>();
    self->parameters->progressiveMode =
            adw_switch_row_get_active(ADW_SWITCH_ROW(self->builder.get("cbProgressiveMode")));
    self->parameters->backgroundType = static_cast<ExportBackgroundType>(
            adw_combo_row_get_selected(ADW_COMBO_ROW(self->builder.get("cbBackgroundType"))));
    self->parameters->format = &self->selectedFormat();
    self->parameters->pageRanges = [self]() {
        if (self->ignoresRanges()) {
            PageRangeVector range;
            range.emplace_back(0, self->pageCount - 1);
            return range;
        }
        GtkWidget* rdRangeCurrent = self->builder.get("rdRangeCurrent");
        GtkWidget* rdRangePages = self->builder.get("rdRangePages");

        if (gtk_check_button_get_active(GTK_CHECK_BUTTON(rdRangePages))) {
            return ElementRange::parse(gtk_editable_get_text(GTK_EDITABLE(self->builder.get("txtPages"))),
                                       self->pageCount);
        }
        if (gtk_check_button_get_active(GTK_CHECK_BUTTON(rdRangeCurrent))) {
            PageRangeVector range;
            range.emplace_back(self->currentPage - 1, self->currentPage - 1);
            return range;
        }

        PageRangeVector range;
        range.emplace_back(0, self->pageCount - 1);
        return range;
    }();
    guint backendIdx = adw_combo_row_get_selected(ADW_COMBO_ROW(self->builder.get("cbtPdfExportBackend")));
    const char* backendId = (backendIdx < self->pdfBackendIds.size()) ? self->pdfBackendIds[backendIdx].c_str() :
                                                                        PdfExportBackend::DEFAULT_ID_STRING;
    self->parameters->pdfExportBackend = PdfExportBackend::fromString(backendId);
    self->parameters->qualityParameter = RasterImageQualityParameter(
            static_cast<ExportQualityCriterion>(
                    adw_combo_row_get_selected(ADW_COMBO_ROW(self->builder.get("cbQuality")))),
            static_cast<int>(adw_spin_row_get_value(ADW_SPIN_ROW(self->builder.get("sbQualityValue")))));
    gtk_window_close(self->window.get());
}
