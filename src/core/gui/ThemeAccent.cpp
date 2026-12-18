#include "ThemeAccent.h"

#include <cstdint>

#include <adwaita.h>

namespace xoj::theme {
auto systemAccentColor() -> std::optional<Color> {
#if ADW_CHECK_VERSION(1, 6, 0)
    // Compile-time guard above; at run time the platform must also report accent colors
    if (adw_get_minor_version() >= 6) {
        AdwStyleManager* manager = adw_style_manager_get_default();
        if (adw_style_manager_get_system_supports_accent_colors(manager)) {
            // The accent itself, not its light/dark "standalone" variant: presets pick the tone (AccentRule::shade)
            GdkRGBA rgba{};
            adw_accent_color_to_rgba(adw_style_manager_get_accent_color(manager), &rgba);
            auto to8 = [](float v) { return static_cast<uint8_t>(v * 255.0f + 0.5f); };
            return Color(to8(rgba.red), to8(rgba.green), to8(rgba.blue), 0xff);
        }
    }
#endif
    return std::nullopt;
}
}  // namespace xoj::theme
