/*
 * Xournal++
 *
 * The style sheet of the colors of blocks
 *
 * @license GNU GPLv2 or later
 */

#include "Colors.h"

#include <algorithm>  // for max, min
#include <cmath>      // for pow

#include <adwaita.h>  // for AdwStyleManager

#include "gui/ThemeAccent.h"  // for systemAccentColor
#include "util/Assert.h"      // for xoj_assert

namespace xoj::blocks {
namespace {

/// The panel of the sidebar, to calculate the accent against
constexpr GdkRGBA LIGHT_PANEL = {235 / 255.F, 235 / 255.F, 237 / 255.F, 1};
constexpr GdkRGBA DARK_PANEL = {46 / 255.F, 46 / 255.F, 50 / 255.F, 1};
/// The blue of libadwaita: where the system has no accent color
constexpr GdkRGBA BLUE = {0x35 / 255.F, 0x84 / 255.F, 0xe4 / 255.F, 1};
/// How much of the accent is in its background
constexpr float TINT = 0.22F;

GdkRGBA mix(const GdkRGBA& a, const GdkRGBA& b, float ofA) {
    return {a.red * ofA + b.red * (1 - ofA), a.green * ofA + b.green * (1 - ofA), a.blue * ofA + b.blue * (1 - ofA), 1};
}
double luminance(const GdkRGBA& c) {
    const auto linear = [](double x) { return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4); };
    return 0.2126 * linear(c.red) + 0.7152 * linear(c.green) + 0.0722 * linear(c.blue);
}
double contrast(const GdkRGBA& a, const GdkRGBA& b) {
    const double x = luminance(a) + 0.05, y = luminance(b) + 0.05;
    return std::max(x, y) / std::min(x, y);
}
GdkRGBA parsed(const char* color) {
    GdkRGBA rgba{};
    gdk_rgba_parse(&rgba, color);
    return rgba;
}
std::string written(const GdkRGBA& c) {
    char* text = gdk_rgba_to_string(&c);
    std::string result = text;
    g_free(text);
    return result;
}

GdkRGBA systemAccent() {
    const auto color = xoj::theme::systemAccentColor();
    return color ? GdkRGBA{color->red / 255.F, color->green / 255.F, color->blue / 255.F, 1} : BLUE;
}

std::string sheet(bool dark, bool highContrast) {
    std::string css;
    const auto rule = [&](const std::string& selectors, const std::string& property) {
        css += selectors + " { " + property + "; }\n";
    };
    const AccentShades accent = accentShades(systemAccent(), dark, highContrast);
    for (const Hue& hue: HUES) {
        const Shades& s = dark ? hue.dark : hue.light;
        const std::string name = hue.name;
        const std::string text = s.text ? (highContrast ? s.strong : s.text) : written(accent.text);
        const std::string background = s.background ? s.background : written(accent.background);
        rule(".blocks-c-" + name, "color: " + text);
        rule(".blocks-bg-" + name, "background-color: " + background);
        // What has a meaning is in our shades too: those of libadwaita for success and warning are under 4.5 on the
        // light panel
        for (const auto& [style, of]: {std::pair{"error", "red"}, {"warning", "yellow"}, {"success", "green"}}) {
            if (name == of) {
                rule(std::string("label.blocks-reading.") + style, "color: " + text);
                // The line around a refused control has the color of the message below it. A shadow takes no room and
                // leaves the ring of the focus, which is inside, as it is. A switch is red all over
                if (std::string(style) == "error") {
                    rule(".blocks-field .field-refused:not(switch)", "box-shadow: 0 0 0 1px " + text);
                }
            }
        }
    }
    rule(std::string(".") + ON_BACKGROUND, "border-radius: " + std::to_string(CORNER) + "px");
    if (highContrast) {
        rule(std::string(".") + ON_BACKGROUND, "box-shadow: inset 0 0 0 1px alpha(currentColor, 0.6)");
    }
    return css;
}

GtkCssProvider* provider() {
    static GtkCssProvider* css = []() {
        GtkCssProvider* made = gtk_css_provider_new();
        gtk_style_context_add_provider_for_display(
                gdk_display_get_default(), GTK_STYLE_PROVIDER(made),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 2);  // Over the sheet for high contrast
        return made;
    }();
    return css;
}

void follow() {
    AdwStyleManager* manager = adw_style_manager_get_default();
    showColors(adw_style_manager_get_dark(manager), adw_style_manager_get_high_contrast(manager));
}

}  // namespace

AccentShades accentShades(const GdkRGBA& accent, bool dark, bool highContrast) {
    const GdkRGBA panel = dark ? DARK_PANEL : LIGHT_PANEL;
    // As dark or as light as it has to be, to be read on all there is
    const GdkRGBA end = dark ? GdkRGBA{1, 1, 1, 1} : GdkRGBA{0, 0, 0, 1};
    const double least = highContrast ? 7.05 : 4.6;
    double onTable = contrast(end, panel);
    for (const Hue& hue: HUES) {
        if (const char* other = (dark ? hue.dark : hue.light).background) {
            onTable = std::min(onTable, contrast(end, parsed(other)));
        }
    }
    xoj_assert(onTable >= least);  // The table leaves room for it
    // A very light accent in dark, or a very dark one in light, leaves no text with enough contrast on its own
    // background: then less of it goes into that
    float tint = TINT;
    while (tint > 0 && contrast(end, mix(accent, panel, tint)) < least) {
        tint -= 0.02F;
    }
    const GdkRGBA background = mix(accent, panel, std::max(tint, 0.F));
    GdkRGBA text = accent;
    for (int step = 0; step <= 100; ++step) {
        text = mix(end, accent, static_cast<float>(step) / 100);
        double worst = std::min(contrast(text, panel), contrast(text, background));
        for (const Hue& hue: HUES) {
            if (const char* other = (dark ? hue.dark : hue.light).background) {
                worst = std::min(worst, contrast(text, parsed(other)));
            }
        }
        if (worst >= least) {
            break;
        }
    }
    return {background, text};
}

std::optional<GdkRGBA> namedColor(std::string_view name, bool dark, bool highContrast) {
    const GdkRGBA panel = dark ? DARK_PANEL : LIGHT_PANEL;
    // The text of the interface, and what of it is left in the panel
    const GdkRGBA text = highContrast ? (dark ? GdkRGBA{1, 1, 1, 1} : GdkRGBA{0, 0, 0, 1}) :
                                        (dark ? GdkRGBA{1, 1, 1, 1} : GdkRGBA{0.196F, 0.196F, 0.216F, 1});
    if (name == "text") {
        return text;
    }
    if (name == "dimmed") {
        return mix(text, panel, highContrast ? 0.85F : 0.7F);
    }
    if (name == "line") {
        return mix(text, panel, highContrast ? 0.6F : 0.2F);
    }
    if (name == "panel") {
        return panel;
    }
    for (const Hue& hue: HUES) {
        if (name == hue.name) {
            const Shades& s = dark ? hue.dark : hue.light;
            return s.text ? parsed(highContrast ? s.strong : s.text) :
                            accentShades(systemAccent(), dark, highContrast).text;
        }
    }
    return std::nullopt;
}

bool isOwnColor(const std::string& color) {
    return color.size() == 7 && color[0] == '#' && color.find_first_not_of("0123456789abcdefABCDEF", 1) == color.npos;
}

const char* inkOn(const GdkRGBA& color) { return luminance(color) > 0.179 ? "black" : "white"; }

const char* markOn(const GdkRGBA& color) {
    // A tint of the ink's own color would leave too little between the two. So the mark goes away from the ink, except
    // where the color is already at the end of that way and nothing would be seen
    const double l = luminance(color);
    return l < 0.08 || (l > 0.179 && l < 0.4) ? "light" : "dark";
}

void showColors(bool dark, bool highContrast) {
    gtk_css_provider_load_from_string(provider(), sheet(dark, highContrast).c_str());
}

void useColors() {
    static const bool once = []() {
        AdwStyleManager* manager = adw_style_manager_get_default();
        const auto changed = G_CALLBACK(+[](AdwStyleManager*, GParamSpec*, gpointer) { follow(); });
        g_signal_connect(manager, "notify::dark", changed, nullptr);
        g_signal_connect(manager, "notify::high-contrast", changed, nullptr);
#if ADW_CHECK_VERSION(1, 6, 0)
        if (adw_get_minor_version() >= 6) {
            g_signal_connect(manager, "notify::accent-color", changed, nullptr);
        }
#endif
        follow();
        return true;
    }();
    (void)once;
}

}  // namespace xoj::blocks
