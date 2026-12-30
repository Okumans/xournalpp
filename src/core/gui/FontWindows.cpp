#include "FontWindows.h"

#include "util/ShippedFonts.h"      // for fontMap
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

namespace xoj::fonts {

static constexpr const char* STORED = "xopp-stored-font";

bool windowSelectsTheFont() { return gtk_check_version(4, 18, 0) == nullptr; }

Description shownFont(const PangoFontDescription* stored) {
    Description shown(pango_font_description_copy(stored));
    if (!windowSelectsTheFont() || !pango_font_description_get_family(stored)) {
        return shown;
    }
    const xoj::util::GObjectSPtr<PangoContext> context(pango_font_map_create_context(fontMap()), xoj::util::adopt);
    const xoj::util::GObjectSPtr<PangoFont> font(pango_font_map_load_font(fontMap(), context.get(), stored),
                                                 xoj::util::adopt);
    if (font) {
        const Description drawn(pango_font_describe(font.get()));
        pango_font_description_set_family(shown.get(), pango_font_description_get_family(drawn.get()));
    }
    return shown;
}

Description chosenFont(const PangoFontDescription* stored, const PangoFontDescription* chosen) {
    Description kept(pango_font_description_copy(chosen));
    const char* before = pango_font_description_get_family(stored);
    const char* after = pango_font_description_get_family(chosen);
    if (before && after && g_strcmp0(after, pango_font_description_get_family(shownFont(stored).get())) == 0) {
        pango_font_description_set_family(kept.get(), before);
    }
    return kept;
}

void setFont(GtkFontDialogButton* button, const PangoFontDescription* stored) {
    // First: what listens to the button reads it
    g_object_set_data_full(
            G_OBJECT(button), STORED, pango_font_description_copy(stored),
            +[](gpointer d) { pango_font_description_free(static_cast<PangoFontDescription*>(d)); });
    gtk_font_dialog_button_set_font_desc(button, shownFont(stored).get());
}

Description getFont(GtkFontDialogButton* button) {
    const PangoFontDescription* chosen = gtk_font_dialog_button_get_font_desc(button);
    if (!chosen) {
        return nullptr;
    }
    const auto* stored = static_cast<PangoFontDescription*>(g_object_get_data(G_OBJECT(button), STORED));
    return stored ? chosenFont(stored, chosen) : Description(pango_font_description_copy(chosen));
}

}  // namespace xoj::fonts
