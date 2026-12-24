#include "PaperSizePane.h"

#include <algorithm>  // for clamp, find
#include <cmath>      // for abs
#include <iterator>   // for distance
#include <utility>    // for move, swap
#include <variant>    // for get

#include "control/settings/Settings.h"   // for Settings
#include "model/FormatDefinitions.h"     // for XOJ_UNITS, XOJ_UNIT_COUNT
#include "util/StringUtils.h"            // for StringUtils
#include "util/i18n.h"                   // for _
#include "util/raii/GObjectSPtr.h"       // for GObjectSPtr
#include "util/raii/GtkPaperSizeUPtr.h"  // for GtkPaperSizeUPtr

using namespace xoj::popup;
using xoj::PageSize;
using xoj::util::GtkPaperSizeUPtr;

namespace {
constexpr auto UI_FILE = "paperSizePane.ui";

const char* nameOf(PaperRatio ratio) {
    switch (ratio) {
        case PaperRatio::FREE:
            return _("Free");
        case PaperRatio::ORIGINAL:
            return _("Original");
        case PaperRatio::SQUARE:
            return "1:1";
        case PaperRatio::R4_3:
            return "4:3";
        case PaperRatio::R3_2:
            return "3:2";
        case PaperRatio::R16_9:
            return "16:9";
        case PaperRatio::R16_10:
            return "16:10";
        case PaperRatio::A_SERIES:
            return _("A series (1:√2)");
        case PaperRatio::LETTER:
            return _("Letter");
        case PaperRatio::CURRENT:
            return _("As it is now");
    }
    return "";
}

PageSize sizeOf(const PaperFormatUtils::PaperFormatMenuOptionVector::value_type& entry) {
    auto* paper = std::get<GtkPaperSizeUPtr>(entry).get();
    return {gtk_paper_size_get_width(paper, GTK_UNIT_POINTS), gtk_paper_size_get_height(paper, GTK_UNIT_POINTS)};
}

void setStrings(AdwComboRow* row, const std::vector<const char*>& names) {
    xoj::util::GObjectSPtr<GtkStringList> model(gtk_string_list_new(nullptr), xoj::util::adopt);
    for (const char* name: names) {
        gtk_string_list_append(model.get(), name);
    }
    adw_combo_row_set_model(row, G_LIST_MODEL(model.get()));
}
}  // namespace

PaperSizePane::PaperSizePane(GladeSearchpath* gladeSearchPath, Settings* settings, PageSize original,
                             std::function<void()> changed):
        settings(settings),
        changed(std::move(changed)),
        model(original),
        unitIndex(std::clamp(settings->getSizeUnitIndex(), 0, XOJ_UNIT_COUNT - 1)),
        builder(gladeSearchPath, UI_FILE),
        paperGroup(ADW_PREFERENCES_GROUP(builder.get("paperGroup"))),
        sizeGroup(ADW_PREFERENCES_GROUP(builder.get("sizeGroup"))),
        paperRow(ADW_COMBO_ROW(builder.get("cbTemplate"))),
        portraitButton(GTK_TOGGLE_BUTTON(builder.get("btPortrait"))),
        landscapeButton(GTK_TOGGLE_BUTTON(builder.get("btLandscape"))),
        widthRow(ADW_SPIN_ROW(builder.get("spinWidth"))),
        heightRow(ADW_SPIN_ROW(builder.get("spinHeight"))),
        ratioRow(ADW_COMBO_ROW(builder.get("cbRatio"))),
        lockButton(GTK_TOGGLE_BUTTON(builder.get("btLockRatio"))),
        unitRow(ADW_COMBO_ROW(builder.get("cbUnit"))) {
    this->refreshing = true;  // Filling the lists is not a choice of the user
    std::vector<const char*> units;
    for (int i = 0; i < XOJ_UNIT_COUNT; ++i) {
        units.push_back(XOJ_UNITS[i].name);
    }
    setStrings(unitRow, units);
    std::vector<const char*> ratios;
    for (auto r: PAPER_RATIOS) {
        ratios.push_back(nameOf(r));
    }
    setStrings(ratioRow, ratios);

    PaperFormatUtils::loadDefaultPaperSizes(paperSizes);
    paperSizes.emplace_back(_("Custom"));
    adw_combo_row_set_model(paperRow, PaperFormatUtils::createPaperFormatModel(paperSizes).get());
    paperSizes.pop_back();  // It has no size

    g_signal_connect(paperRow, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer d) {
                         auto* self = static_cast<PaperSizePane*>(d);
                         const guint selected = adw_combo_row_get_selected(row);
                         if (self->refreshing || selected >= self->paperSizes.size()) {
                             return;
                         }
                         PageSize paper = sizeOf(self->paperSizes[selected]);
                         const bool landscape = self->model.isLandscape().value_or(false);
                         if ((paper.width > paper.height) != landscape) {
                             std::swap(paper.width, paper.height);
                         }
                         self->model.setPaper(paper);
                         self->refresh();
                     }),
                     this);

    // Not a group of radio buttons: a square is neither
    const auto orientationToggled = G_CALLBACK(+[](GtkToggleButton* button, gpointer d) {
        auto* self = static_cast<PaperSizePane*>(d);
        if (self->refreshing) {
            return;
        }
        if (gtk_toggle_button_get_active(button)) {
            self->model.setLandscape(button == self->landscapeButton);
        }
        self->refresh();
    });
    g_signal_connect(portraitButton, "toggled", orientationToggled, this);
    g_signal_connect(landscapeButton, "toggled", orientationToggled, this);

    g_signal_connect(widthRow, "notify::value", G_CALLBACK(+[](AdwSpinRow* row, GParamSpec*, gpointer d) {
                         auto* self = static_cast<PaperSizePane*>(d);
                         self->userTyped(row, self->model.getSize().width, &PaperSizeModel::setWidth);
                     }),
                     this);
    g_signal_connect(heightRow, "notify::value", G_CALLBACK(+[](AdwSpinRow* row, GParamSpec*, gpointer d) {
                         auto* self = static_cast<PaperSizePane*>(d);
                         self->userTyped(row, self->model.getSize().height, &PaperSizeModel::setHeight);
                     }),
                     this);

    g_signal_connect(ratioRow, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer d) {
                         auto* self = static_cast<PaperSizePane*>(d);
                         const guint selected = adw_combo_row_get_selected(row);
                         if (self->refreshing || selected >= PAPER_RATIOS.size()) {
                             return;
                         }
                         self->model.setRatio(PAPER_RATIOS[selected]);
                         self->refresh();
                     }),
                     this);
    g_signal_connect(lockButton, "toggled", G_CALLBACK(+[](GtkToggleButton* button, gpointer d) {
                         auto* self = static_cast<PaperSizePane*>(d);
                         if (!self->refreshing) {
                             self->model.setRatioLocked(gtk_toggle_button_get_active(button));
                             self->refresh();
                         }
                     }),
                     this);

    g_signal_connect(unitRow, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer d) {
                         auto* self = static_cast<PaperSizePane*>(d);
                         const guint selected = adw_combo_row_get_selected(row);
                         if (self->refreshing || selected >= static_cast<guint>(XOJ_UNIT_COUNT)) {
                             return;
                         }
                         self->unitIndex = static_cast<int>(selected);
                         self->refresh();
                     }),
                     this);

    g_signal_connect_swapped(builder.get("btReset"), "clicked", G_CALLBACK(+[](PaperSizePane* self) {
                                 self->model.reset();
                                 self->refresh();
                             }),
                             this);
    this->refreshing = false;
}

void PaperSizePane::explainOrientation(const char* text) {
    adw_action_row_set_subtitle(ADW_ACTION_ROW(builder.get("rowOrientation")), text);
}

double PaperSizePane::unit() const { return XOJ_UNITS[this->unitIndex].scale; }

void PaperSizePane::userTyped(AdwSpinRow* row, double shown, void (PaperSizeModel::*setter)(double)) {
    if (this->refreshing) {
        return;
    }
    const double value = adw_spin_row_get_value(row);
    // The row shows two decimals, and takes them for the value when it loses the focus: nobody has changed anything
    if (std::abs(value - shown / unit()) < 0.00501) {
        return;
    }
    (this->model.*setter)(value * unit());
    refresh();
}

size_t PaperSizePane::findPaper(PageSize size) const {
    const auto same = [&size](const auto& entry) {
        const PageSize paper = sizeOf(entry);
        const auto near = [](double a, double b) { return std::abs(a - b) < 0.5; };
        return (near(paper.width, size.width) && near(paper.height, size.height)) ||
               (near(paper.height, size.width) && near(paper.width, size.height));
    };
    return static_cast<size_t>(std::distance(this->paperSizes.begin(),
                                             std::find_if(this->paperSizes.begin(), this->paperSizes.end(), same)));
}

std::string PaperSizePane::describe(PageSize size) const {
    std::string text = PaperFormatUtils::formatDimension(size.width / unit()) + " \u00d7 " +
                       PaperFormatUtils::formatDimension(size.height / unit()) + " " + XOJ_UNITS[this->unitIndex].name;
    if (const size_t paper = findPaper(size); paper < this->paperSizes.size()) {
        // A known paper size: lead with its name ("A4 \u00b7 210 \u00d7 297 mm")
        auto* names = GTK_STRING_LIST(adw_combo_row_get_model(this->paperRow));
        text = std::string(gtk_string_list_get_string(names, static_cast<guint>(paper))) + " \u00b7 " + text;
    }
    return text;
}

void PaperSizePane::refresh() {
    if (this->refreshing) {
        return;
    }
    this->refreshing = true;
    const PageSize size = this->model.getSize();
    for (const auto& [row, length]: {std::pair{this->widthRow, size.width}, {this->heightRow, size.height}}) {
        gtk_adjustment_configure(adw_spin_row_get_adjustment(row), length / unit(), this->model.getMinLength() / unit(),
                                 this->model.getMaxLength() / unit(), 1, 10, 0);
    }
    adw_combo_row_set_selected(this->paperRow, static_cast<guint>(findPaper(size)));
    const auto landscape = this->model.isLandscape();
    gtk_toggle_button_set_active(this->portraitButton, landscape == false);
    gtk_toggle_button_set_active(this->landscapeButton, landscape == true);
    const auto ratio = std::find(PAPER_RATIOS.begin(), PAPER_RATIOS.end(), this->model.getRatio());
    adw_combo_row_set_selected(this->ratioRow, static_cast<guint>(std::distance(PAPER_RATIOS.begin(), ratio)));
    gtk_toggle_button_set_active(this->lockButton, this->model.isRatioLocked());
    adw_combo_row_set_selected(this->unitRow, static_cast<guint>(this->unitIndex));
    this->refreshing = false;
    this->changed();
}

void PaperSizePane::commit() {
    adw_spin_row_update(this->widthRow);
    adw_spin_row_update(this->heightRow);
    this->settings->setSizeUnitIndex(this->unitIndex);
}

void PaperSizePane::activateOnEnter(AdwSpinRow* row, GtkWidget* button) {
    auto* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType state,
                                    gpointer button) -> gboolean {
                         if ((state & gtk_accelerator_get_default_mod_mask()) == 0 &&
                             (key == GDK_KEY_Return || key == GDK_KEY_KP_Enter || key == GDK_KEY_ISO_Enter)) {
                             gtk_widget_activate(GTK_WIDGET(button));
                             return true;
                         }
                         return false;
                     }),
                     button);
    gtk_widget_add_controller(GTK_WIDGET(row), keys);
}

void PaperSizePane::activateOnEnter(GtkWidget* button) {
    activateOnEnter(this->widthRow, button);
    activateOnEnter(this->heightRow, button);
}
