#include "SelectBackgroundColorDialog.h"

#include <cstdint>  // for uint32_t
#include <memory>   // for unique_ptr
#include <string>   // for allocator
#include <utility>  // for move

#include <glib.h>  // for g_free, g_strdup_printf

#include "control/Control.h"            // for Control
#include "control/settings/Settings.h"  // for SElement, Settings
#include "util/Color.h"
#include "util/i18n.h"             // for _
#include "util/raii/GLibGuards.h"  // for GErrorGuard
#include "util/safe_casts.h"       // for as_unsigned

SelectBackgroundColorDialog::SelectBackgroundColorDialog(Control* control, std::function<void(Color)> callback):
        control(control), dialog(gtk_color_dialog_new(), xoj::util::adopt), callback(std::move(callback)) {
    lastBackgroundColors.fill(Util::rgb_to_GdkRGBA(Colors::white));
    Settings* settings = control->getSettings();
    SElement& el = settings->getCustomElement("lastUsedPageBgColor");

    int count = 0;
    el.getInt("count", count);

    auto index = 0ULL;

    for (int i = 0; i < count && index < LAST_BACKGROUND_COLOR_COUNT; i++) {
        int iColor{};
        char* settingName = g_strdup_printf("color%02i", i);
        bool read = el.getInt(settingName, iColor);
        g_free(settingName);

        if (!read) {
            continue;
        }

        lastBackgroundColors[index] = Util::rgb_to_GdkRGBA(Color(as_unsigned(iColor)));

        ++index;
    }

    gtk_color_dialog_set_title(dialog.get(), _("Select background color"));
    gtk_color_dialog_set_modal(dialog.get(), true);
    gtk_color_dialog_set_with_alpha(dialog.get(), false);
}

void SelectBackgroundColorDialog::show(GtkWindow* parent) {
    gtk_color_dialog_choose_rgba(
            dialog.get(), parent, &lastBackgroundColors[0], nullptr,
            +[](GObject* source, GAsyncResult* res, gpointer data) {
                std::unique_ptr<SelectBackgroundColorDialog> self(static_cast<SelectBackgroundColorDialog*>(data));
                xoj::util::GErrorGuard err{};
                GdkRGBA* rgba =
                        gtk_color_dialog_choose_rgba_finish(GTK_COLOR_DIALOG(source), res, xoj::util::out_ptr(err));
                if (rgba) {
                    GdkRGBA color = *rgba;
                    gdk_rgba_free(rgba);
                    self->storeLastUsedValuesInSettings(color);
                    self->callback(Util::GdkRGBA_to_argb(color));
                } else if (err && !g_error_matches(err.get(), GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED)) {
                    g_warning("Select background color dialog error: %s", err->message);
                }
            },
            this);
}

void SelectBackgroundColorDialog::storeLastUsedValuesInSettings(GdkRGBA color) {
    for (auto& lastBackgroundColor: lastBackgroundColors) {
        if (gdk_rgba_equal(&lastBackgroundColor, &color)) {
            // The new color is already in the list, do not save
            return;
        }
    }

    Settings* settings = control->getSettings();
    SElement& el = settings->getCustomElement("lastUsedPageBgColor");

    // Move all colors one step back
    for (size_t i = LAST_BACKGROUND_COLOR_COUNT - 1; i > 0; i--) {
        lastBackgroundColors[i] = lastBackgroundColors[i - 1];
    }

    lastBackgroundColors[0] = color;

    el.setInt("count", LAST_BACKGROUND_COLOR_COUNT);
    for (size_t i = 0; i < LAST_BACKGROUND_COLOR_COUNT; i++) {
        char* settingName = g_strdup_printf("color%02zu", i);
        el.setIntHex(settingName, int(uint32_t(Util::GdkRGBA_to_argb(lastBackgroundColors[i]))));
        g_free(settingName);
    }

    settings->customSettingsChanged();
}
