#include "ExportDialog.h"

#include <algorithm>  // for min
#include <memory>     // for make_unique
#include <string>   // for string
#include <utility>  // for move
#include <vector>   // for vector

#include <glib-object.h>  // for G_CALLBACK, g_signal_connect

#include "control/exportformat/ExportFormatRegistry.h"
#include "control/jobs/ExportParameters.h"
#include "control/settings/Settings.h"
#include "gui/Builder.h"
#include "gui/form/Form.h"
#include "util/ElementRange.h"  // for parse, PageRangeVector
#include "util/PlaceholderString.h"
#include "util/i18n.h"
#include "util/raii/GObjectSPtr.h"

class GladeSearchpath;

namespace {
constexpr auto UI_FILE = "exportSettings.ui";
constexpr auto UI_DIALOG_NAME = "exportDialog";
}  // namespace

using namespace xoj::popup;

ExportDialog::ExportDialog(GladeSearchpath* gladeSearchPath, const xoj::exporting::ExportFormatRegistry& formats,
                           size_t currentPage, size_t pageCount, bool hasPdfBackground,
                           std::function<void(std::unique_ptr<ExportParameters>)> callbackFun, Document* doc,
                           Settings* settings, std::optional<std::vector<size_t>> initialSelectedPages):
        currentPage(currentPage),
        pageCount(pageCount),
        hasPdfBackground(hasPdfBackground),
        formats(formats.getFormats()),
        settings(settings),
        builder(gladeSearchPath, UI_FILE),
        callbackFun(std::move(callbackFun)) {
    window.reset(GTK_WINDOW(builder.get(UI_DIALOG_NAME)));

    if (const char* subtitle = adw_action_row_get_subtitle(ADW_ACTION_ROW(builder.get("cbtExportFormat")))) {
        this->plainSubtitle = subtitle;
    }

    const bool hasCurrentPage = currentPage >= 1 && currentPage <= pageCount;
    this->picker = std::make_unique<PagePicker>(gladeSearchPath, doc, settings, pageCount,
                                                hasCurrentPage ? std::optional(currentPage - 1) : std::nullopt, [this] {
                                                    showChoice();
                                                    updateRange();
                                                });
    gtk_box_append(GTK_BOX(builder.get("exportContent")), this->picker->getWidget());

    const bool showPicker = this->pageCount > 1;
    gtk_widget_set_visible(builder.get("exportPickerSeparator"), showPicker);
    gtk_widget_set_visible(this->picker->getWidget(), showPicker);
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

    // The list of formats
    xoj::util::GObjectSPtr<GtkStringList> formatModel(gtk_string_list_new(nullptr), xoj::util::adopt);
    for (const auto& format: this->formats) {
        gtk_string_list_append(formatModel.get(), format->getName());
    }
    auto* formatRow = ADW_COMBO_ROW(builder.get("cbtExportFormat"));
    // Keep the chosen format name readable when a long description subtitle wraps beside it
    xoj::util::GObjectSPtr<GtkListItemFactory> formatFactory(gtk_signal_list_item_factory_new(), xoj::util::adopt);
    g_signal_connect(formatFactory.get(), "setup",
                     G_CALLBACK(+[](GtkSignalListItemFactory*, GtkListItem* item, gpointer) {
                         GtkWidget* label = gtk_label_new(nullptr);
                         gtk_label_set_xalign(GTK_LABEL(label), 0.0F);
                         gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
                         gtk_list_item_set_child(item, label);
                     }),
                     nullptr);
    g_signal_connect(
            formatFactory.get(), "bind", G_CALLBACK(+[](GtkSignalListItemFactory*, GtkListItem* item, gpointer) {
                auto* label = GTK_LABEL(gtk_list_item_get_child(item));
                const char* text = gtk_string_object_get_string(GTK_STRING_OBJECT(gtk_list_item_get_item(item)));
                gtk_label_set_text(label, text);
                const int chars = text ? static_cast<int>(g_utf8_strlen(text, -1)) : 0;
                gtk_label_set_width_chars(label, std::min(chars, 18));
            }),
            nullptr);
    adw_combo_row_set_factory(formatRow, formatFactory.get());
    // Separate list factory so the open dropdown keeps libadwaita's check mark on the selected format
    xoj::util::GObjectSPtr<GtkListItemFactory> listFactory(gtk_signal_list_item_factory_new(), xoj::util::adopt);
    g_signal_connect(listFactory.get(), "setup",
                     G_CALLBACK(+[](GtkSignalListItemFactory*, GtkListItem* item, gpointer) {
                         GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
                         GtkWidget* label = gtk_label_new(nullptr);
                         gtk_label_set_xalign(GTK_LABEL(label), 0.0F);
                         gtk_widget_set_hexpand(label, true);
                         GtkWidget* icon = gtk_image_new_from_icon_name("object-select-symbolic");
                         gtk_widget_set_opacity(icon, 0.0);
                         gtk_box_append(GTK_BOX(box), label);
                         gtk_box_append(GTK_BOX(box), icon);
                         gtk_list_item_set_child(item, box);
                     }),
                     nullptr);
    g_signal_connect(
            listFactory.get(), "bind", G_CALLBACK(+[](GtkSignalListItemFactory*, GtkListItem* item, gpointer data) {
                auto* combo = ADW_COMBO_ROW(data);
                auto syncMark = +[](GObject* obj, GParamSpec*, gpointer itemPtr) {
                    auto* c = ADW_COMBO_ROW(obj);
                    auto* it = GTK_LIST_ITEM(itemPtr);
                    GtkWidget* b = gtk_list_item_get_child(it);
                    GtkWidget* ic = b ? gtk_widget_get_last_child(b) : nullptr;
                    if (ic) {
                        gtk_widget_set_opacity(
                                ic, adw_combo_row_get_selected_item(c) == gtk_list_item_get_item(it) ? 1.0 : 0.0);
                    }
                };
                GtkWidget* box = gtk_list_item_get_child(item);
                auto* label = GTK_LABEL(gtk_widget_get_first_child(box));
                const char* text = gtk_string_object_get_string(GTK_STRING_OBJECT(gtk_list_item_get_item(item)));
                gtk_label_set_text(label, text);
                syncMark(G_OBJECT(combo), nullptr, item);
                g_signal_connect(combo, "notify::selected-item", G_CALLBACK(syncMark), item);
            }),
            formatRow);
    g_signal_connect(listFactory.get(), "unbind",
                     G_CALLBACK(+[](GtkSignalListItemFactory*, GtkListItem* item, gpointer data) {
                         g_signal_handlers_disconnect_by_data(data, item);
                     }),
                     formatRow);
    adw_combo_row_set_list_factory(formatRow, listFactory.get());
    adw_combo_row_set_model(formatRow, G_LIST_MODEL(formatModel.get()));

    auto visibilityCb = +[](GObject*, GParamSpec*, ExportDialog* self) {
        self->showFormat();
        const auto options = self->selectedFormat().getCapabilities();
        gtk_widget_set_visible(self->builder.get("cbBackgroundType"), options.background);
        gtk_widget_set_visible(self->builder.get("groupOptions"),
                               options.background || options.imageQuality || options.progressiveLayers ||
                                       (options.pdfBackend && self->hasPdfBackground));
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
        if (button == GTK_CHECK_BUTTON(self->builder.get("rdRangeCurrent")) && self->picker->isValid()) {
            self->picker->scrollToSelection();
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

    // Pre-seed from sidebar selection if provided
    const bool preselected = initialSelectedPages && !initialSelectedPages->empty();
    if (preselected) {
        this->picker->setChoice(PageChoice::ofPages(*initialSelectedPages, this->pageCount));
        showChoice();
    }
    visibilityCb(G_OBJECT(builder.get("cbtExportFormat")), nullptr, this);
    if (preselected) {
        this->picker->scrollToSelection();
    }

    g_signal_connect_swapped(builder.get("btOk"), "clicked", G_CALLBACK(ExportDialog::onSuccessCallback), this);

    // The format is the first thing to settle
    g_signal_connect_after(window.get(), "map",
                           G_CALLBACK(+[](GtkWidget*, gpointer format) { gtk_widget_grab_focus(GTK_WIDGET(format)); }),
                           builder.get("cbtExportFormat"));

    g_signal_connect_swapped(window.get(), "close-request", G_CALLBACK(+[](ExportDialog* self) {
                                 self->picker->stop();
                                 if (self->confirmed && self->parameters) {
                                     self->callbackFun(std::move(self->parameters));
                                 }
                                 return false;
                             }),
                             this);
}

ExportDialog::~ExportDialog() = default;

const xoj::exporting::ExportFormat& ExportDialog::selectedFormat() {
    const guint row = adw_combo_row_get_selected(ADW_COMBO_ROW(builder.get("cbtExportFormat")));
    // Nothing selected can only happen with an empty list
    return *this->formats.at(row);
}

namespace {
/// Where the last values of the fields of each format are stored
constexpr auto OPTIONS_SETTINGS = "exportOptions";
}  // namespace

void ExportDialog::keepOptions() {
    if (this->form) {
        this->lastValues[this->formFormat] = this->form->getValues();
    }
}

void ExportDialog::showFormat() {
    const auto& format = selectedFormat();
    auto* row = ADW_ACTION_ROW(builder.get("cbtExportFormat"));
    const std::string description = format.getDescription();
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), false);  // The words may be a plugin's
    adw_action_row_set_subtitle(row, description.empty() ? this->plainSubtitle.c_str() : description.c_str());

    if (this->form && this->formFormat == format.getId()) {
        return;
    }
    keepOptions();
    auto* page =
            ADW_PREFERENCES_PAGE(gtk_widget_get_ancestor(builder.get("cbtExportFormat"), ADW_TYPE_PREFERENCES_PAGE));
    if (this->formGroup) {
        adw_preferences_page_remove(page, this->formGroup);
        this->formGroup = nullptr;
        this->form.reset();
    }
    auto fields = format.getOptions();
    if (fields.empty()) {
        this->formFormat.clear();
        return;
    }
    this->formFormat = format.getId();
    if (!this->lastValues.contains(this->formFormat) && this->settings) {
        std::string stored;
        if (this->settings->getCustomElement(OPTIONS_SETTINGS).getString(this->formFormat, stored)) {
            const auto value = xoj::json::parse(stored);
            if (const auto* object = value ? std::get_if<xoj::json::Object>(&value->data) : nullptr) {
                this->lastValues[this->formFormat] = *object;
            }
        }
    }
    this->form = std::make_unique<xoj::form::Form>(std::move(fields), this->lastValues[this->formFormat]);
    this->form->setListener({.submitted = [this] {
        if (gtk_widget_get_sensitive(this->builder.get("btOk"))) {
            onSuccessCallback(this);
        }
    }});
    this->formGroup = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    // Under "Options" with the rows of the app, where the format has any of those
    const auto capabilities = format.getCapabilities();
    if (!capabilities.background && !capabilities.imageQuality && !capabilities.progressiveLayers &&
        !(capabilities.pdfBackend && this->hasPdfBackground)) {
        adw_preferences_group_set_title(this->formGroup, _("Options"));
    }
    this->form->addTo(this->formGroup);
    adw_preferences_page_add(page, this->formGroup);
}

bool ExportDialog::ignoresRanges() { return !selectedFormat().getCapabilities().pageRanges; }

PageChoice ExportDialog::readChoice() {
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(builder.get("rdRangePages")))) {
        return {PageChoice::Scope::RANGE, gtk_editable_get_text(GTK_EDITABLE(builder.get("txtPages")))};
    }
    if (gtk_check_button_get_active(GTK_CHECK_BUTTON(builder.get("rdRangeCurrent")))) {
        return {PageChoice::Scope::CURRENT};
    }
    return {PageChoice::Scope::ALL};
}

void ExportDialog::showChoice() {
    const PageChoice& choice = this->picker->getChoice();
    const char* row = choice.scope == PageChoice::Scope::RANGE   ? "rdRangePages" :
                      choice.scope == PageChoice::Scope::CURRENT ? "rdRangeCurrent" :
                                                                   "rdRangeAll";
    this->syncing = true;
    gtk_check_button_set_active(GTK_CHECK_BUTTON(builder.get(row)), true);
    gtk_editable_set_text(GTK_EDITABLE(builder.get("txtPages")), choice.range.c_str());
    this->syncing = false;
}

void ExportDialog::updateRange() {
    GtkWidget* txtPages = builder.get("txtPages");

    this->picker->setChoice(readChoice());
    const bool valid = this->picker->isValid();
    const size_t count = this->picker->getSelectedCount();

    const bool allPages = ignoresRanges();
    gtk_widget_set_sensitive(builder.get("groupPages"), !allPages);
    gtk_widget_set_sensitive(this->picker->getWidget(), !allPages);
    gtk_widget_set_sensitive(builder.get("btOk"), allPages || valid);
    if (valid || allPages) {
        gtk_widget_remove_css_class(txtPages, "error");
    } else {
        gtk_widget_add_css_class(txtPages, "error");
    }

    this->picker->setSummary(allPages ? std::string(_("Exports all pages")) :
                                        FS(_F("{1} of {2} pages") % count % this->pageCount));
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
            adw_action_row_set_subtitle(ADW_ACTION_ROW(quality), _("dpi"));
            adw_spin_row_set_adjustment(quality, GTK_ADJUSTMENT(self->builder.getObject("adjustmentDpi")));
            break;
        case EXPORT_QUALITY_WIDTH:
        case EXPORT_QUALITY_HEIGHT:
            adw_action_row_set_subtitle(ADW_ACTION_ROW(quality), _("px"));
            adw_spin_row_set_adjustment(quality, GTK_ADJUSTMENT(self->builder.getObject("adjustmentHeightWidth")));
            break;
        default:
            break;
    }
}

void ExportDialog::onSuccessCallback(ExportDialog* self) {
    // Commit a number typed in the quality field
    adw_spin_row_update(ADW_SPIN_ROW(self->builder.get("sbQualityValue")));

    if (self->form && !self->form->validate()) {
        return;  // The field says what is wrong
    }
    self->confirmed = true;
    self->parameters = std::make_unique<ExportParameters>();
    if (self->form) {
        self->parameters->options = self->form->getValues();
        if (self->settings) {
            if (const auto stored = xoj::json::write(xoj::json::Value{self->parameters->options})) {
                self->settings->getCustomElement(OPTIONS_SETTINGS).setString(self->formFormat, *stored);
                self->settings->customSettingsChanged(SettingsGroup::None);
            }
        }
    }
    self->parameters->progressiveMode =
            adw_switch_row_get_active(ADW_SWITCH_ROW(self->builder.get("cbProgressiveMode")));
    self->parameters->backgroundType = static_cast<ExportBackgroundType>(
            adw_combo_row_get_selected(ADW_COMBO_ROW(self->builder.get("cbBackgroundType"))));
    self->parameters->format =
            self->formats.at(adw_combo_row_get_selected(ADW_COMBO_ROW(self->builder.get("cbtExportFormat"))));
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
