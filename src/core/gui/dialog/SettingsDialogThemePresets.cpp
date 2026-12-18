#include "SettingsDialogThemePresets.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <utility>

#include <adwaita.h>

#include "control/settings/Settings.h"
#include "gui/ThemeAccent.h"
#include "util/PathUtil.h"
#include "util/Util.h"
#include "util/i18n.h"

#include "SettingsDialogPaletteTab.h"

namespace {
auto buttonColor(GtkWidget* button) -> Color {
    const GdkRGBA* c = gtk_color_dialog_button_get_rgba(GTK_COLOR_DIALOG_BUTTON(button));
    return c ? Util::GdkRGBA_to_argb(*c) : Colors::black;
}

void setButtonColor(GtkWidget* button, Color color) {
    GdkRGBA rgba = Util::rgb_to_GdkRGBA(color);
    gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(button), &rgba);
}

auto lowerCase(std::string s) -> std::string {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

struct PromptData {
    SettingsDialogThemePresets* self;
    ThemePreset base;
    GtkWidget* entry;
};
}  // namespace

SettingsDialogThemePresets::SettingsDialogThemePresets(Builder& builder, Settings* settings,
                                                       SettingsDialogPaletteTab& paletteTab, GtkWindow* window):
        builder(builder), settings(settings), paletteTab(paletteTab), window(window) {
    g_signal_connect_swapped(builder.get("cbThemePreset"), "notify::selected",
                             G_CALLBACK(+[](SettingsDialogThemePresets* self) { self->onSelectionChanged(); }), this);

    // Editing any of the values makes the selection "Custom"
    auto custom = G_CALLBACK(+[](SettingsDialogThemePresets* self) {
        if (!self->updating) {
            self->selectCustom();
        }
    });
    for (const char* id: {"colorBorder", "colorBackground", "colorSelection"}) {
        g_signal_connect_swapped(builder.get(id), "notify::rgba", custom, this);
    }
    g_signal_connect_swapped(builder.get("cbThemeVariant"), "notify::selected", custom, this);
    g_signal_connect_swapped(paletteTab.getListBox(), "selected-rows-changed", custom, this);

    g_signal_connect_swapped(builder.get("btThemePresetSave"), "clicked",
                             G_CALLBACK(+[](SettingsDialogThemePresets* self) {
                                 self->promptName(_("Save Current as Preset"), "", self->fromWidgets(""));
                             }),
                             this);
    g_signal_connect_swapped(
            builder.get("btThemePresetDuplicate"), "clicked", G_CALLBACK(+[](SettingsDialogThemePresets* self) {
                if (const ThemePreset* p = self->selectedPreset()) {
                    ThemePreset copy = *p;
                    // Keep the page border the preset resolves to right now
                    copy.pageBorderColor = ThemePresets::resolvePageBorder(copy, self->accent);
                    self->promptName(_("Duplicate Preset"), displayName(*p) + " " + _("copy"), std::move(copy));
                }
            }),
            this);
    g_signal_connect_swapped(builder.get("btThemePresetDelete"), "clicked",
                             G_CALLBACK(+[](SettingsDialogThemePresets* self) {
                                 const ThemePreset* p = self->selectedPreset();
                                 if (p && !p->builtin) {
                                     ThemePresets::deleteUserPreset(Util::getConfigSubfolder("themes"), p->name);
                                     self->rebuildList("");
                                 }
                             }),
                             this);
}

auto SettingsDialogThemePresets::displayName(const ThemePreset& preset) -> std::string {
    if (preset.builtin) {
        return preset.name == ThemePresets::DARK_ID ? _("Dark") : _("Light");
    }
    return preset.name;
}

auto SettingsDialogThemePresets::selectedPreset() const -> const ThemePreset* {
    guint idx = adw_combo_row_get_selected(ADW_COMBO_ROW(builder.get("cbThemePreset")));
    if (idx == 0 || idx == GTK_INVALID_LIST_POSITION || idx > presets.size()) {
        return nullptr;
    }
    return &presets[idx - 1];
}

void SettingsDialogThemePresets::load() {
    accent = xoj::theme::systemAccentColor();
    adw_switch_row_set_active(ADW_SWITCH_ROW(builder.get("cbThemePresetFollowSystem")),
                              settings->isThemePresetFollowSystem());
    pendingPageColor.reset();

    // Prefer the preset applied last, then any preset showing the current look
    const std::string last = settings->getThemePresetName();
    rebuildList(last);
}

void SettingsDialogThemePresets::rebuildList(const std::string& selectName) {
    updating = true;
    presets = ThemePresets::builtinPresets();
    for (auto& p: ThemePresets::loadUserPresets(Util::getConfigSubfolder("themes"))) {
        presets.push_back(std::move(p));
    }

    GtkStringList* model = GTK_STRING_LIST(adw_combo_row_get_model(ADW_COMBO_ROW(builder.get("cbThemePreset"))));
    guint n = g_list_model_get_n_items(G_LIST_MODEL(model));
    gtk_string_list_splice(model, 0, n, nullptr);
    gtk_string_list_append(model, _("Custom"));
    for (const auto& p: presets) {
        gtk_string_list_append(model, displayName(p).c_str());
    }

    guint pick = 0;
    for (size_t i = 0; i < presets.size() && !pick; i++) {
        if (presets[i].name == selectName && ThemePresets::matches(*settings, presets[i], accent)) {
            pick = static_cast<guint>(i + 1);
        }
    }
    for (size_t i = 0; i < presets.size() && !pick; i++) {
        if (ThemePresets::matches(*settings, presets[i], accent)) {
            pick = static_cast<guint>(i + 1);
        }
    }
    adw_combo_row_set_selected(ADW_COMBO_ROW(builder.get("cbThemePreset")), pick);
    updating = false;
    updateButtons();
}

void SettingsDialogThemePresets::updateButtons() {
    const ThemePreset* p = selectedPreset();
    gtk_widget_set_sensitive(builder.get("btThemePresetDuplicate"), p != nullptr);
    gtk_widget_set_sensitive(builder.get("btThemePresetDelete"), p != nullptr && !p->builtin);
}

void SettingsDialogThemePresets::selectCustom() {
    if (adw_combo_row_get_selected(ADW_COMBO_ROW(builder.get("cbThemePreset"))) == 0) {
        return;
    }
    updating = true;
    adw_combo_row_set_selected(ADW_COMBO_ROW(builder.get("cbThemePreset")), 0);
    updating = false;
    updateButtons();
}

void SettingsDialogThemePresets::onSelectionChanged() {
    if (updating) {
        return;
    }
    if (const ThemePreset* p = selectedPreset()) {
        applyToWidgets(*p);
    }
    updateButtons();
}

void SettingsDialogThemePresets::applyToWidgets(const ThemePreset& preset) {
    updating = true;
    setButtonColor(builder.get("colorBorder"), ThemePresets::resolvePageBorder(preset, accent));
    setButtonColor(builder.get("colorBackground"), preset.betweenPagesColor);
    setButtonColor(builder.get("colorSelection"), preset.selectionMarkerColor);
    if (preset.variant) {
        guint idx = *preset.variant == THEME_VARIANT_FORCE_LIGHT ?
                            1 :
                            (*preset.variant == THEME_VARIANT_FORCE_DARK ? 2 : 0);
        adw_combo_row_set_selected(ADW_COMBO_ROW(builder.get("cbThemeVariant")), idx);
    }
    if (!preset.palette.empty()) {
        paletteTab.selectPalette(ThemePresets::resolvePalettePath(preset));
    }
    pendingPageColor = preset.pageColor;
    updating = false;
}

auto SettingsDialogThemePresets::fromWidgets(const std::string& name) const -> ThemePreset {
    ThemePreset p;
    p.name = name;
    p.betweenPagesColor = buttonColor(builder.get("colorBackground"));
    p.pageColor = pendingPageColor.value_or(settings->getPageTemplateSettings().getBackgroundColor());
    p.pageBorderColor = buttonColor(builder.get("colorBorder"));
    p.selectionMarkerColor = buttonColor(builder.get("colorSelection"));
    p.palette = paletteTab.getSelectedPalette().value_or(settings->getColorPaletteSetting());
    switch (adw_combo_row_get_selected(ADW_COMBO_ROW(builder.get("cbThemeVariant")))) {
        case 1:
            p.variant = THEME_VARIANT_FORCE_LIGHT;
            break;
        case 2:
            p.variant = THEME_VARIANT_FORCE_DARK;
            break;
        default:
            p.variant = THEME_VARIANT_USE_SYSTEM;
            break;
    }
    return p;
}

void SettingsDialogThemePresets::promptName(const std::string& title, const std::string& initial, ThemePreset base) {
    GtkWidget* dialog = adw_message_dialog_new(window, title.c_str(), _("Name of the new preset"));
    adw_message_dialog_add_responses(ADW_MESSAGE_DIALOG(dialog), "cancel", _("_Cancel"), "save", _("_Save"), nullptr);
    adw_message_dialog_set_response_appearance(ADW_MESSAGE_DIALOG(dialog), "save", ADW_RESPONSE_SUGGESTED);
    adw_message_dialog_set_default_response(ADW_MESSAGE_DIALOG(dialog), "save");
    adw_message_dialog_set_close_response(ADW_MESSAGE_DIALOG(dialog), "cancel");

    GtkWidget* entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), initial.c_str());
    gtk_entry_set_activates_default(GTK_ENTRY(entry), true);
    gtk_widget_set_name(entry, "themePresetName");
    adw_message_dialog_set_extra_child(ADW_MESSAGE_DIALOG(dialog), entry);

    auto valid = [](const std::string& n) {
        const std::string l = lowerCase(n);
        return !n.empty() && l != ThemePresets::DARK_ID && l != ThemePresets::LIGHT_ID && l != lowerCase(_("Dark")) &&
               l != lowerCase(_("Light")) && l != lowerCase(_("Custom"));
    };
    adw_message_dialog_set_response_enabled(ADW_MESSAGE_DIALOG(dialog), "save", valid(initial));
    g_signal_connect(entry, "changed", G_CALLBACK(+[](GtkEditable* e, gpointer d) {
                         std::string n = gtk_editable_get_text(e);
                         const std::string l = lowerCase(n);
                         bool ok = !n.empty() && l != ThemePresets::DARK_ID && l != ThemePresets::LIGHT_ID &&
                                   l != lowerCase(_("Dark")) && l != lowerCase(_("Light")) &&
                                   l != lowerCase(_("Custom"));
                         adw_message_dialog_set_response_enabled(ADW_MESSAGE_DIALOG(d), "save", ok);
                     }),
                     dialog);

    auto* data = new PromptData{this, std::move(base), entry};
    g_signal_connect_data(
            dialog, "response", G_CALLBACK(+[](AdwMessageDialog*, const char* response, gpointer d) {
                auto* data = static_cast<PromptData*>(d);
                if (std::string_view(response) == "save") {
                    ThemePreset preset = std::move(data->base);
                    preset.name = gtk_editable_get_text(GTK_EDITABLE(data->entry));
                    preset.builtin = false;
                    data->self->storeUserPreset(std::move(preset));
                }
            }),
            data, +[](gpointer d, GClosure*) { delete static_cast<PromptData*>(d); }, GConnectFlags(0));
    gtk_window_present(GTK_WINDOW(dialog));
}

void SettingsDialogThemePresets::storeUserPreset(ThemePreset preset) {
    if (!ThemePresets::saveUserPreset(Util::getConfigSubfolder("themes"), preset)) {
        g_warning("Could not save theme preset \"%s\"", preset.name.c_str());
        return;
    }
    const std::string name = preset.name;
    rebuildList(name);
    // The new preset equals the current widgets only when saved from them; select it either way
    for (size_t i = 0; i < presets.size(); i++) {
        if (presets[i].name == name) {
            updating = true;
            adw_combo_row_set_selected(ADW_COMBO_ROW(builder.get("cbThemePreset")), static_cast<guint>(i + 1));
            updating = false;
            updateButtons();
        }
    }
}

void SettingsDialogThemePresets::save() {
    if (pendingPageColor) {
        PageTemplateSettings tpl = settings->getPageTemplateSettings();
        tpl.setBackgroundColor(*pendingPageColor);
        settings->setPageTemplateSettings(tpl);
    }
    const ThemePreset* p = selectedPreset();
    settings->setThemePresetName(p ? p->name : std::string());
    settings->setThemePresetFollowSystem(
            adw_switch_row_get_active(ADW_SWITCH_ROW(builder.get("cbThemePresetFollowSystem"))));
}
