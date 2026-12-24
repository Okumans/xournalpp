#include "PageTransformDialog.h"

#include <algorithm>     // for find, count_if, any_of, clamp
#include <cmath>         // for abs
#include <numeric>       // for iota
#include <shared_mutex>  // for shared_lock
#include <string>        // for string
#include <utility>       // for move

#include "model/Document.h"              // for Document
#include "pdf/base/PdfDocumentEditor.h"  // for PdfDocumentEditor
#include "util/ElementRange.h"           // for parseSelection
#include "util/PlaceholderString.h"      // for PlaceholderString
#include "util/Util.h"                   // for execInUiThread
#include "util/i18n.h"                   // for _, _F, FS
#include "util/raii/GObjectSPtr.h"       // for GObjectSPtr

using namespace xoj::popup;
using xoj::PageChange;
using xoj::PageOverview;

namespace {
constexpr auto UI_FILE = "pageTransform.ui";
constexpr auto UI_DIALOG_NAME = "pageTransformDialog";
/// Entries of the list of what becomes of the content
constexpr guint FIT_SCALE = 0;
constexpr guint FIT_KEEP = 1;

std::vector<PageOverview> lookAt(Document& doc) {
    std::shared_lock lock(doc);
    return PageOverview::of(doc);
}

/// With several pages selected, the current one need not be among them
size_t chooseReference(size_t current, const std::vector<size_t>& selected) {
    const bool among = std::find(selected.begin(), selected.end(), current) != selected.end();
    return selected.size() > 1 && !among ? selected.front() : current;
}

void setVisible(GtkWidget* widget, bool visible) { gtk_widget_set_visible(widget, visible); }
}  // namespace

PageTransformDialog::PageTransformDialog(GladeSearchpath* gladeSearchPath, Settings* settings, Document* doc,
                                         size_t currentPage, std::vector<size_t> selected,
                                         std::function<void(const std::vector<size_t>&, const PageChange&)> callback):
        gladeSearchPath(gladeSearchPath),
        settings(settings),
        doc(doc),
        overview(lookAt(*doc)),
        currentPage(currentPage),
        selectedPages(std::move(selected)),
        referencePage(chooseReference(currentPage, this->selectedPages)),
        builder(gladeSearchPath, UI_FILE),
        pane(gladeSearchPath, settings, this->overview.at(this->referencePage).size, [this] { update(); }),
        callback(std::move(callback)),
        window(GTK_WINDOW(builder.get(UI_DIALOG_NAME))),
        preview(GTK_DRAWING_AREA(builder.get("preview")), doc, settings) {
    auto* column = GTK_BOX(builder.get("settingsColumn"));
    gtk_box_prepend(column, GTK_WIDGET(pane.getSizeGroup()));
    gtk_box_prepend(column, GTK_WIDGET(pane.getPaperGroup()));
    adw_preferences_group_add(pane.getSizeGroup(), builder.get("spinScale"));

    pane.explainOrientation(_("The paper only, the page is not turned"));

    this->updating = true;
    setUpContentRows();
    setUpPageRows();
    this->updating = false;
    pane.refresh();

    GtkWidget* okButton = builder.get("btOk");
    g_signal_connect_swapped(okButton, "clicked", G_CALLBACK(+[](PageTransformDialog* self) {
                                 self->pane.commit();
                                 adw_spin_row_update(ADW_SPIN_ROW(self->builder.get("spinScale")));
                                 if (auto pages = self->getPages(); !pages.empty()) {
                                     self->result.emplace(std::move(pages), self->getChange());
                                     gtk_window_close(self->window.get());
                                 }
                             }),
                             this);
    pane.activateOnEnter(okButton);
    PaperSizePane::activateOnEnter(ADW_SPIN_ROW(builder.get("spinScale")), okButton);

    g_signal_connect_swapped(
            window.get(), "close-request", G_CALLBACK(+[](PageTransformDialog* self) -> gboolean {
                // Nothing may read the document while it is changed
                self->preview.stop();
                if (self->picker) {
                    self->picker->stop();
                }
                if (self->result) {
                    // A large PDF file takes a moment, and there may be an error to show: the window
                    // has to be gone by then
                    Util::execInUiThread([callback = std::move(self->callback), result = std::move(*self->result)] {
                        callback(result.first, result.second);
                    });
                    self->result.reset();
                }
                return false;
            }),
            this);
    gtk_window_set_focus(window.get(), pane.getInitialFocus());
}

PageTransformDialog::~PageTransformDialog() = default;

void PageTransformDialog::setUpContentRows() {
    const auto connectTurn = [this](const char* button, auto handler) {
        g_signal_connect_swapped(builder.get(button), "clicked", G_CALLBACK(handler), this);
    };
    connectTurn("btTurnLeft", +[](PageTransformDialog* self) { self->turn(270); });
    connectTurn("btTurnRight", +[](PageTransformDialog* self) { self->turn(90); });
    connectTurn("btTurnOver", +[](PageTransformDialog* self) { self->turn(180); });

    const auto changed = G_CALLBACK(+[](GObject*, GParamSpec*, PageTransformDialog* self) { self->update(); });
    g_signal_connect(builder.get("swAnnotations"), "notify::active", changed, this);

    g_signal_connect(builder.get("spinScale"), "notify::value",
                     G_CALLBACK(+[](AdwSpinRow* row, GParamSpec*, PageTransformDialog* self) {
                         auto& model = self->pane.getModel();
                         const double value = adw_spin_row_get_value(row) / 100;
                         // The row shows a rounded number
                         if (!self->updating && std::abs(value - model.getScale()) > 0.000501) {
                             model.setScale(value);
                             self->pane.refresh();
                         }
                     }),
                     this);

    // A pattern is drawn anew for any size, so that only the annotations are concerned: these are not to change
    const bool hasContent = this->overview[this->referencePage].background != PageOverview::Background::PATTERN;
    adw_combo_row_set_selected(ADW_COMBO_ROW(builder.get("cbFit")), hasContent ? FIT_SCALE : FIT_KEEP);
    g_signal_connect(builder.get("cbFit"), "notify::selected", changed, this);

    const std::array<const char*, 9> places{_("Top left"),    _("Top"),    _("Top right"),
                                            _("Left"),        _("Centre"), _("Right"),
                                            _("Bottom left"), _("Bottom"), _("Bottom right")};
    auto* grid = GTK_GRID(builder.get("anchorGrid"));
    for (size_t i = 0; i < places.size(); ++i) {
        GtkWidget* button = gtk_check_button_new();
        this->anchors[i] = GTK_CHECK_BUTTON(button);
        gtk_widget_set_tooltip_text(button, places[i]);
        gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, places[i], -1);
        if (i > 0) {
            gtk_check_button_set_group(this->anchors[i], this->anchors[0]);
        }
        gtk_grid_attach(grid, button, static_cast<int>(i % 3), static_cast<int>(i / 3), 1, 1);
    }
    gtk_check_button_set_active(this->anchors[0], true);
    for (auto* button: this->anchors) {
        g_signal_connect(button, "notify::active", changed, this);
    }
}

void PageTransformDialog::setUpPageRows() {
    const size_t count = this->overview.size();
    setVisible(builder.get("pagesGroup"), count > 1);

    xoj::util::GObjectSPtr<GtkStringList> names(gtk_string_list_new(nullptr), xoj::util::adopt);
    const auto add = [&](Scope scope, const std::string& name) {
        this->scopes.push_back(scope);
        gtk_string_list_append(names.get(), name.c_str());
    };
    add(Scope::CURRENT, FS(_F("This page ({1})") % (this->currentPage + 1)));
    if (this->selectedPages.size() > 1) {
        add(Scope::SELECTED, FS(_F("Selected pages ({1})") % this->selectedPages.size()));
    }
    add(Scope::ALL, FS(_F("All pages ({1})") % count));
    add(Scope::RANGE, _("Some pages…"));
    auto* row = ADW_COMBO_ROW(builder.get("cbPages"));
    adw_combo_row_set_model(row, G_LIST_MODEL(names.get()));
    adw_combo_row_set_selected(row, this->selectedPages.size() > 1 ? 1 : 0);
    g_signal_connect(row, "notify::selected",
                     G_CALLBACK(+[](GObject*, GParamSpec*, PageTransformDialog* self) { self->update(); }), this);

    g_signal_connect(builder.get("swSameSize"), "notify::active",
                     G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, PageTransformDialog* self) {
                         if (!self->updating) {
                             self->sameSize = adw_switch_row_get_active(row);
                             self->update();
                         }
                     }),
                     this);

    auto* range = GTK_EDITABLE(builder.get("txtPages"));
    gtk_editable_set_text(range, std::to_string(this->referencePage + 1).c_str());
    g_signal_connect(range, "changed", G_CALLBACK(+[](GtkEditable*, PageTransformDialog* self) { self->update(); }),
                     this);
    g_signal_connect_swapped(builder.get("btPickPages"), "clicked",
                             G_CALLBACK(+[](PageTransformDialog* self) { self->showPicker(); }), this);
}

void PageTransformDialog::showPicker() {
    if (!this->picker) {
        // Large documents have many thumbnails: only for those who want them
        this->picker = std::make_unique<PagePicker>(
                this->gladeSearchPath, this->doc, this->settings, this->overview.size(), this->currentPage, [this] {
                    const std::string range = ElementRange::format(this->picker->getSelection());
                    gtk_editable_set_text(GTK_EDITABLE(builder.get("txtPages")), range.c_str());
                });
        adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(builder.get("pickerView")), this->picker->getWidget());
    }
    this->picker->setChoice({PageChoice::Scope::RANGE, gtk_editable_get_text(GTK_EDITABLE(builder.get("txtPages")))});
    this->picker->scrollToSelection();
    update();
    adw_navigation_view_push_by_tag(ADW_NAVIGATION_VIEW(builder.get("navigation")), "picker");
}

void PageTransformDialog::turn(int degreesCW) {
    this->pane.getModel().turn(degreesCW);
    this->pane.refresh();
}

auto PageTransformDialog::getScope() const -> Scope {
    auto* row = ADW_COMBO_ROW(const_cast<Builder&>(this->builder).get("cbPages"));
    return this->scopes.at(adw_combo_row_get_selected(row));
}

auto PageTransformDialog::getPages() const -> std::vector<size_t> {
    switch (getScope()) {
        case Scope::CURRENT:
            return {this->currentPage};
        case Scope::SELECTED:
            return this->selectedPages;
        case Scope::ALL: {
            std::vector<size_t> all(this->overview.size());
            std::iota(all.begin(), all.end(), 0);
            return all;
        }
        case Scope::RANGE:
            break;
    }
    auto* entry = GTK_EDITABLE(const_cast<Builder&>(this->builder).get("txtPages"));
    std::vector<size_t> pages;
    if (const auto chosen = ElementRange::parseSelection(gtk_editable_get_text(entry), this->overview.size())) {
        for (size_t i = 0; i < chosen->size(); ++i) {
            if ((*chosen)[i]) {
                pages.push_back(i);
            }
        }
    }
    return pages;
}

auto PageTransformDialog::getChange() const -> PageChange {
    auto& widgets = const_cast<Builder&>(this->builder);
    const auto& model = this->pane.getModel();
    PageChange change;
    change.degreesCW = model.getDegrees();
    if (this->sameSize.value_or(!model.getFactor())) {
        change.size = model.getSize();
    } else {
        change.factor = model.getFactor().value_or(model.getScale());
    }
    change.fit = adw_combo_row_get_selected(ADW_COMBO_ROW(widgets.get("cbFit"))) == FIT_SCALE ? PageChange::Fit::SCALE :
                                                                                                PageChange::Fit::KEEP;
    for (size_t i = 0; i < this->anchors.size(); ++i) {
        if (gtk_check_button_get_active(this->anchors[i])) {
            change.anchor = {static_cast<double>(i % 3) / 2, static_cast<double>(i / 3) / 2};
        }
    }
    change.annotations = adw_switch_row_get_active(ADW_SWITCH_ROW(widgets.get("swAnnotations")));
    return change;
}

void PageTransformDialog::update() {
    if (this->updating) {
        return;
    }
    this->updating = true;

    const auto& model = this->pane.getModel();
    const auto pages = getPages();
    const auto change = getChange();
    const auto anyPage = [&](auto&& test) {
        return std::any_of(pages.begin(), pages.end(), [&](size_t p) { return test(this->overview[p]); });
    };

    // Which pages
    const bool ranged = getScope() == Scope::RANGE;
    GtkWidget* entry = builder.get("txtPages");
    setVisible(entry, ranged);
    if (pages.empty()) {
        gtk_widget_add_css_class(entry, "error");
    } else {
        gtk_widget_remove_css_class(entry, "error");
    }
    adw_switch_row_set_active(ADW_SWITCH_ROW(builder.get("swSameSize")), change.size.has_value());
    setVisible(builder.get("swSameSize"),
               anyPage([&](const auto& p) { return !xoj::nearlyEqual(p.size, this->overview[pages.front()].size); }));
    if (this->picker) {
        this->picker->setSummary(FS(_F("{1} of {2} pages") % pages.size() % this->overview.size()));
    }

    // The rotation
    const int degrees = model.getDegrees();
    adw_action_row_set_subtitle(ADW_ACTION_ROW(builder.get("rowTurn")), degrees == 90  ? _("90° clockwise") :
                                                                        degrees == 180 ? _("180°") :
                                                                        degrees == 270 ? _("90° counter-clockwise") :
                                                                                         _("Not turned"));

    // The scale
    const PageOverview& reference = this->overview[this->referencePage];
    const double shortest = std::min(reference.size.width, reference.size.height);
    const double longest = std::max(reference.size.width, reference.size.height);
    gtk_adjustment_configure(adw_spin_row_get_adjustment(ADW_SPIN_ROW(builder.get("spinScale"))),
                             model.getScale() * 100, 100 * model.getMinLength() / std::max(shortest, 1.0),
                             100 * model.getMaxLength() / std::max(longest, 1.0), 5, 25, 0);

    // What moves
    const bool annotated = anyPage([](const auto& p) { return p.annotated; });
    const bool hasContent = anyPage([](const auto& p) { return p.background != PageOverview::Background::PATTERN; });
    setVisible(builder.get("swAnnotations"), annotated);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(builder.get("swAnnotations")),
                                change.annotations ? _("What you wrote and drew moves with the page") :
                                                     _("What you wrote and drew stays as it is"));
    setVisible(builder.get("contentGroup"), hasContent || (annotated && change.annotations));
    setVisible(builder.get("rowAnchor"), change.fit == PageChange::Fit::KEEP);

    updateNotes(pages, change);

    const bool impossible = !xoj::pdf::PdfDocumentEditor::isSupported() &&
                            anyPage([](const auto& p) { return p.background == PageOverview::Background::PDF; });
    adw_banner_set_revealed(ADW_BANNER(builder.get("bannerNoPdf")), impossible);
    gtk_widget_set_sensitive(builder.get("btOk"), !pages.empty() && !impossible);

    // The page to look at: the one the dialog was opened for, if it is concerned at all
    const bool shown = pages.empty() || std::find(pages.begin(), pages.end(), this->referencePage) != pages.end();
    const size_t page = shown ? this->referencePage : pages.front();
    this->preview.show(page, change);
    updateSummary(page, change);
    this->updating = false;
}

void PageTransformDialog::updateSummary(size_t page, const PageChange& change) {
    const auto before = this->overview[page].size;
    const auto after = change.forPage(before).size;
    gtk_label_set_text(GTK_LABEL(builder.get("lbSize")), this->pane.describe(after).c_str());

    std::string text;
    if (!xoj::nearlyEqual(before, after)) {
        text = FS(_F("Before: {1}") % this->pane.describe(before));
    }
    if (this->overview.size() > 1) {
        const std::string number = FS(_F("Page {1}") % (page + 1));
        text = text.empty() ? number : number + " \u00b7 " + text;
    }
    gtk_label_set_text(GTK_LABEL(builder.get("lbBefore")), text.c_str());
}

void PageTransformDialog::updateNotes(const std::vector<size_t>& pages, const PageChange& change) {
    const auto count = [&](auto&& test) {
        return static_cast<size_t>(
                std::count_if(pages.begin(), pages.end(), [&](size_t p) { return test(this->overview[p]); }));
    };
    const size_t outside = count([&](const PageOverview& p) { return p.losesAnnotations(change); });
    const size_t cutImages = count([&](const PageOverview& p) {
        return p.background == PageOverview::Background::IMAGE && p.cutsBackground(change);
    });

    std::string text;
    if (outside > 0) {
        text = pages.size() == 1 ? std::string(_("Some annotations end up outside the page")) :
                                   FS(_F("Pages with annotations that end up outside: {1}") % outside);
    }
    if (cutImages > 0) {
        text += text.empty() ? "" : "\n";
        text += _("What is cut off the background image is lost once the document is closed");
    }
    setVisible(builder.get("notes"), !text.empty());
    gtk_label_set_text(GTK_LABEL(builder.get("lbNotes")), text.c_str());
}
