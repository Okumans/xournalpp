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

/// Combo index of the theme variant row <-> variant (the row lists: system default, light, dark)
auto variantToIndex(ThemeVariant v) -> guint {
    switch (v) {
        case THEME_VARIANT_FORCE_LIGHT:
            return 1;
        case THEME_VARIANT_FORCE_DARK:
            return 2;
        default:
            return 0;
    }
}

auto variantFromIndex(guint idx) -> ThemeVariant {
    switch (idx) {
        case 1:
            return THEME_VARIANT_FORCE_LIGHT;
        case 2:
            return THEME_VARIANT_FORCE_DARK;
        default:
            return THEME_VARIANT_USE_SYSTEM;
    }
}

/// A user preset must not shadow a built-in one (nor the "Custom" entry)
auto isValidPresetName(const std::string& name) -> bool {
    const std::string l = lowerCase(name);
    return !name.empty() && l != ThemePresets::DARK_ID && l != ThemePresets::LIGHT_ID && l != lowerCase(_("Dark")) &&
           l != lowerCase(_("Light")) && l != lowerCase(_("Custom"));
}

/// The colors a preset resolves to right now become fixed values (for copies that outlive the system accent)
void bakeAccent(ThemePreset& preset, std::optional<Color> accent) {
    for (const ThemePresets::ColorField& f: ThemePresets::COLOR_FIELDS) {
        f.value(preset) = ThemePresets::resolveColor(f, preset, accent);
        if (AccentRule* rule = f.accent(preset)) {
            *rule = AccentRule{};
        }
    }
}

struct PromptData {
    SettingsDialogThemePresets* self;
    ThemePreset base;
    GtkWidget* entry;
};
}  // namespace

SettingsDialogThemePresets::SettingsDialogThemePresets(Builder& builder, Settings* settings,
                                                       SettingsDialogPaletteTab& paletteTab, GtkWindow* window):
        builder(builder),
        settings(settings),
        paletteTab(paletteTab),
        window(window),
        gallery(GTK_FLOW_BOX(builder.get("themePresetGallery")), [this]() { onSelectionChanged(); }) {
    // Editing any of the values makes the selection "Custom"
    auto custom = G_CALLBACK(+[](SettingsDialogThemePresets* self) {
        if (self->listensToUser()) {
            self->selectCustom();
            self->refreshPreviews();
        }
    });
    for (const ThemePresets::ColorField& f: ThemePresets::COLOR_FIELDS) {
        if (f.widgetId) {
            connect(builder.get(f.widgetId), "notify::rgba", custom);
        }
    }
    connect(builder.get("cbThemeVariant"), "notify::selected", custom);
    connect(paletteTab.getListBox(), "selected-rows-changed", custom);

    // Following the system: the style rows are meaningful, the theme variant stays "Use system default"
    GObject* follow = G_OBJECT(builder.get("cbThemePresetFollowSystem"));
    for (const char* id: {"cbThemePresetForLight", "cbThemePresetForDark"}) {
        g_object_bind_property(follow, "active", builder.get(id), "sensitive", G_BINDING_SYNC_CREATE);
    }
    g_object_bind_property(follow, "active", builder.get("cbThemeVariant"), "sensitive",
                           GBindingFlags(G_BINDING_SYNC_CREATE | G_BINDING_INVERT_BOOLEAN));
    connect(follow, "notify::active", G_CALLBACK(+[](SettingsDialogThemePresets* self) {
                if (adw_switch_row_get_active(ADW_SWITCH_ROW(self->builder.get("cbThemePresetFollowSystem")))) {
                    self->updating = true;
                    adw_combo_row_set_selected(ADW_COMBO_ROW(self->builder.get("cbThemeVariant")),
                                               variantToIndex(THEME_VARIANT_USE_SYSTEM));
                    self->updating = false;
                }
                if (self->listensToUser()) {
                    self->refreshPreviews();
                }
            }));
    connect(builder.get("cbShowPageShadow"), "notify::active", G_CALLBACK(+[](SettingsDialogThemePresets* self) {
                self->refreshPreviews();
                self->showStylePreviews();
            }));
    connect(builder.get("cbThemePresetForLight"), "notify::selected",
            G_CALLBACK(+[](SettingsDialogThemePresets* self) { self->rememberStyleChoices(); }));
    connect(builder.get("cbThemePresetForDark"), "notify::selected",
            G_CALLBACK(+[](SettingsDialogThemePresets* self) { self->rememberStyleChoices(); }));

    connect(builder.get("btThemePresetSave"), "clicked", G_CALLBACK(+[](SettingsDialogThemePresets* self) {
                self->promptName(_("Save Current as Preset"), "", self->fromWidgets(""));
            }));
    connect(builder.get("btThemePresetDuplicate"), "clicked", G_CALLBACK(+[](SettingsDialogThemePresets* self) {
                if (const ThemePreset* p = self->selectedPreset()) {
                    ThemePreset copy = *p;
                    bakeAccent(copy, self->accent);
                    self->promptName(_("Duplicate Preset"), displayName(*p) + " " + _("copy"), std::move(copy));
                }
            }));
    connect(builder.get("btThemePresetDelete"), "clicked", G_CALLBACK(+[](SettingsDialogThemePresets* self) {
                const ThemePreset* p = self->selectedPreset();
                if (p && !p->builtin) {
                    ThemePresets::deleteUserPreset(ThemePresets::userPresetDir(), p->name);
                    self->rebuildList("", self->fromWidgets(""));
                }
            }));
}

SettingsDialogThemePresets::~SettingsDialogThemePresets() {
    for (const auto& object: connected) {
        g_signal_handlers_disconnect_by_data(object.get(), this);
    }
}

void SettingsDialogThemePresets::connect(gpointer object, const char* signal, GCallback callback) {
    g_signal_connect_swapped(object, signal, callback, this);
    connected.emplace_back(G_OBJECT(object), xoj::util::ref);
}

auto SettingsDialogThemePresets::listensToUser() const -> bool {
    // A window that gets closed is hidden first, and taking its lists apart changes what is selected in them
    return !updating && gtk_widget_get_visible(GTK_WIDGET(window));
}

auto SettingsDialogThemePresets::displayName(const ThemePreset& preset) -> std::string {
    if (preset.builtin) {
        return preset.name == ThemePresets::DARK_ID ? _("Dark") : _("Light");
    }
    return preset.name;
}

auto SettingsDialogThemePresets::selectedPreset() const -> const ThemePreset* {
    const size_t idx = gallery.getSelected();
    return idx == 0 || idx > presets.size() ? nullptr : &presets[idx - 1];
}

void SettingsDialogThemePresets::load() {
    accent = xoj::theme::systemAccentColor();
    adw_switch_row_set_active(ADW_SWITCH_ROW(builder.get("cbThemePresetFollowSystem")),
                              settings->isThemePresetFollowSystem());
    if (followSystem()) {
        adw_combo_row_set_selected(ADW_COMBO_ROW(builder.get("cbThemeVariant")),
                                   variantToIndex(THEME_VARIANT_USE_SYSTEM));
    }
    pending.reset();
    lightStylePreset = settings->getThemePresetForLightStyle();
    darkStylePreset = settings->getThemePresetForDarkStyle();

    // Prefer the preset applied last, then any preset showing the current look
    const std::string last = settings->getThemePresetName();
    rebuildList(last, ThemePresets::fromSettings(*settings, ""));
    showStylePreviews();
}

bool SettingsDialogThemePresets::givesLook(const ThemePreset& preset, const ThemePreset& look) const {
    return std::all_of(ThemePresets::COLOR_FIELDS.begin(), ThemePresets::COLOR_FIELDS.end(),
                       [&](const ThemePresets::ColorField& f) {
                           return ThemePresets::resolveColor(f, look, accent) ==
                                  ThemePresets::resolveColor(f, preset, accent);
                       }) &&
           (preset.palette.empty() || look.palette == ThemePresets::resolvePalettePath(preset)) &&
           // While following the system the variant is not the preset's to choose
           (!preset.variant || followSystem() || look.variant == preset.variant);
}

void SettingsDialogThemePresets::rebuildList(const std::string& selectName, const ThemePreset& look) {
    updating = true;
    presets = ThemePresets::allPresets();

    size_t pick = 0;
    for (const bool byName: {true, false}) {
        for (size_t i = 0; i < presets.size() && !pick; i++) {
            if ((!byName || presets[i].name == selectName) && givesLook(presets[i], look)) {
                pick = i + 1;
            }
        }
    }
    std::vector<std::string> names = {_("Custom")};
    for (const auto& p: presets) {
        names.push_back(displayName(p));
    }
    gallery.setCards(names, pick);
    refreshPreviews();

    // Presets to follow the system style with: any preset, no "Custom" entry
    const std::pair<const char*, const std::string*> styleRows[] = {{"cbThemePresetForLight", &lightStylePreset},
                                                                    {"cbThemePresetForDark", &darkStylePreset}};
    for (const auto& [id, name]: styleRows) {
        GtkStringList* styleModel = GTK_STRING_LIST(adw_combo_row_get_model(ADW_COMBO_ROW(builder.get(id))));
        gtk_string_list_splice(styleModel, 0, g_list_model_get_n_items(G_LIST_MODEL(styleModel)), nullptr);
        guint selected = 0;
        for (size_t i = 0; i < presets.size(); i++) {
            gtk_string_list_append(styleModel, displayName(presets[i]).c_str());
            if (presets[i].name == *name) {
                selected = static_cast<guint>(i);
            }
        }
        adw_combo_row_set_selected(ADW_COMBO_ROW(builder.get(id)), selected);
    }
    updating = false;
    updateButtons();
}

void SettingsDialogThemePresets::rememberStyleChoices() {
    if (!listensToUser()) {
        return;
    }
    auto nameAt = [&](const char* id, const std::string& fallback) {
        guint idx = adw_combo_row_get_selected(ADW_COMBO_ROW(builder.get(id)));
        return idx < presets.size() ? presets[idx].name : fallback;
    };
    lightStylePreset = nameAt("cbThemePresetForLight", lightStylePreset);
    darkStylePreset = nameAt("cbThemePresetForDark", darkStylePreset);
}

void SettingsDialogThemePresets::updateButtons() {
    const ThemePreset* p = selectedPreset();
    gtk_widget_set_sensitive(builder.get("btThemePresetDuplicate"), p != nullptr);
    gtk_widget_set_sensitive(builder.get("btThemePresetDelete"), p != nullptr && !p->builtin);
}

void SettingsDialogThemePresets::selectCustom() {
    gallery.select(0);
    updateButtons();
}

void SettingsDialogThemePresets::onSelectionChanged() {
    if (!listensToUser()) {
        return;
    }
    if (const ThemePreset* p = selectedPreset()) {
        applyToWidgets(*p);
    }
    updateButtons();
}

void SettingsDialogThemePresets::applyToWidgets(const ThemePreset& preset) {
    updating = true;
    for (const ThemePresets::ColorField& f: ThemePresets::COLOR_FIELDS) {
        if (f.widgetId) {
            setButtonColor(builder.get(f.widgetId), ThemePresets::resolveColor(f, preset, accent));
        }
    }
    // While following the system the variant is not the preset's to choose
    if (preset.variant && !followSystem()) {
        adw_combo_row_set_selected(ADW_COMBO_ROW(builder.get("cbThemeVariant")), variantToIndex(*preset.variant));
    }
    if (!preset.palette.empty()) {
        paletteTab.selectPalette(ThemePresets::resolvePalettePath(preset));
    }
    pending = preset;  // carries the values that have no widget
    updating = false;
    refreshPreviews();
}

auto SettingsDialogThemePresets::fromWidgets(const std::string& name) const -> ThemePreset {
    ThemePreset p = pending ? *pending : ThemePresets::fromSettings(*settings, name);
    p.name = name;
    p.builtin = false;
    for (const ThemePresets::ColorField& f: ThemePresets::COLOR_FIELDS) {
        if (f.widgetId) {
            f.value(p) = buttonColor(builder.get(f.widgetId));  // already resolved: no accent flag
        } else {
            f.value(p) = ThemePresets::resolveColor(f, p, accent);  // carried along: the current system accent
        }
        if (AccentRule* rule = f.accent(p)) {
            *rule = AccentRule{};
        }
    }
    p.palette = chosenPalette();
    if (followSystem()) {
        p.variant = std::nullopt;
    } else {
        p.variant = chosenVariant();
    }
    return p;
}

auto SettingsDialogThemePresets::chosenVariant() const -> ThemeVariant {
    return variantFromIndex(adw_combo_row_get_selected(ADW_COMBO_ROW(builder.get("cbThemeVariant"))));
}

auto SettingsDialogThemePresets::chosenPalette() const -> fs::path {
    return paletteTab.getSelectedPalette().value_or(settings->getColorPaletteSetting());
}

auto SettingsDialogThemePresets::previewOf(ThemePreset preset) const -> xoj::theme::ThemePreview {
    // What a preset leaves alone stays as chosen in the dialog
    if (preset.palette.empty()) {
        preset.palette = chosenPalette();
    }
    if (!preset.variant || followSystem()) {
        preset.variant = chosenVariant();
    }
    return {std::move(preset), accent, isPageShadowShown()};
}

void SettingsDialogThemePresets::refreshPreviews() {
    if (gallery.size() != presets.size() + 1) {
        return;  // still loading
    }
    const auto current = previewOf(fromWidgets(""));
    current.showIn(GTK_DRAWING_AREA(builder.get("themeColorsPreview")));
    gallery.setPreview(0, current);
    for (size_t i = 0; i < presets.size(); i++) {
        gallery.setPreview(i + 1, previewOf(presets[i]));
    }
}

void SettingsDialogThemePresets::showStylePreviews() {
    const std::pair<const char*, ThemeVariant> rows[] = {{"cbThemePresetForLight", THEME_VARIANT_FORCE_LIGHT},
                                                         {"cbThemePresetForDark", THEME_VARIANT_FORCE_DARK}};
    for (const auto& [id, variant]: rows) {
        showThemePreviews(ADW_COMBO_ROW(builder.get(id)), [this, variant = variant](guint position) {
            // The preset gets shown in this style, whatever its own variant
            auto preset = presets.at(position);
            preset.variant = variant;
            if (preset.palette.empty()) {
                preset.palette = chosenPalette();
            }
            return xoj::theme::ThemePreview(std::move(preset), accent, isPageShadowShown());
        });
    }
}

auto SettingsDialogThemePresets::isPageShadowShown() const -> bool {
    return adw_switch_row_get_active(ADW_SWITCH_ROW(builder.get("cbShowPageShadow")));
}

auto SettingsDialogThemePresets::followSystem() const -> bool {
    return adw_switch_row_get_active(ADW_SWITCH_ROW(builder.get("cbThemePresetFollowSystem")));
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

    adw_message_dialog_set_response_enabled(ADW_MESSAGE_DIALOG(dialog), "save", isValidPresetName(initial));
    g_signal_connect(entry, "changed", G_CALLBACK(+[](GtkEditable* e, gpointer d) {
                         adw_message_dialog_set_response_enabled(ADW_MESSAGE_DIALOG(d), "save",
                                                                 isValidPresetName(gtk_editable_get_text(e)));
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
    if (!ThemePresets::saveUserPreset(ThemePresets::userPresetDir(), preset)) {
        g_warning("Could not save theme preset \"%s\"", preset.name.c_str());
        return;
    }
    const std::string name = preset.name;
    rebuildList(name, fromWidgets(""));
    // The new preset equals the current widgets only when saved from them; select it either way
    for (size_t i = 0; i < presets.size(); i++) {
        if (presets[i].name == name) {
            gallery.select(i + 1);
            updateButtons();
        }
    }
}

void SettingsDialogThemePresets::save() {
    if (pending) {
        for (const ThemePresets::ColorField& f: ThemePresets::COLOR_FIELDS) {
            if (!f.widgetId) {
                f.set(*settings, ThemePresets::resolveColor(f, *pending, accent));
            }
        }
    }
    const ThemePreset* p = selectedPreset();
    settings->setThemePresetName(p ? p->name : std::string());
    settings->setThemePresetFollowSystem(followSystem());
    settings->setThemePresetForLightStyle(lightStylePreset);
    settings->setThemePresetForDarkStyle(darkStylePreset);
}
