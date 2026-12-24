#include "util/ShippedFonts.h"

#include <mutex>   // for mutex, lock_guard, call_once
#include <string>  // for u8string
#include <system_error>
#include <vector>

#include <glib.h>
#include <pango/pangocairo.h>

#ifdef XOJ_HAVE_FONTCONFIG
#include <fontconfig/fontconfig.h>
#include <pango/pangofc-fontmap.h>
#endif
#if defined(_WIN32) && !PANGO_VERSION_CHECK(1, 56, 0)
#include <pango/pangowin32.h>
#endif

#include "util/PathUtil.h"     // for findResourcePath, getDataPath
#include "util/StringUtils.h"  // for char_cast

#include "filesystem.h"

namespace {

/// The font files in the "fonts" folder of the program's resources
const std::vector<fs::path>& shippedFonts() {
    static const std::vector<fs::path> files = [] {
        fs::path folder = Util::findResourcePath(fs::path("fonts") / "OFL.txt");
        if (folder.empty()) {
            folder = Util::getDataPath() / "fonts";
        }
        std::vector<fs::path> found;
        std::error_code error;
        for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
            if (const auto extension = it->path().extension(); extension == ".ttf" || extension == ".otf") {
                found.push_back(it->path());
            }
        }
        if (found.empty()) {
            g_warning("No shipped fonts in \"%s\": other fonts are used instead", char_cast(folder.u8string().c_str()));
        }
        return found;
    }();
    return files;
}

void warnUnusable(const fs::path& file) {
    g_warning("The shipped font \"%s\" can not be used: another font is used instead",
              char_cast(file.u8string().c_str()));
}

#ifdef XOJ_HAVE_FONTCONFIG
/**
 * Fontconfig's application fonts belong to its configuration, which all threads share. GTK replaces the configuration
 * when fonts are installed while the program runs: add them again to the new one.
 */
void addToFontconfig(PangoFcFontMap* map) {
    static std::mutex mutex;
    static const FcConfig* filled = nullptr;
    FcConfig* current = nullptr;
    {
        std::lock_guard lock(mutex);
        current = FcConfigGetCurrent();
        if (current != filled) {
            for (const auto& file: shippedFonts()) {
                if (!FcConfigAppFontAddFile(current, reinterpret_cast<const FcChar8*>(file.u8string().c_str()))) {
                    warnUnusable(file);
                }
            }
            filled = current;
        }
    }
    // A font map which was used before the fonts were added (GTK makes the main thread's early) has to forget
    // what it found then
    thread_local const FcConfig* seen = nullptr;
    if (seen != current) {
        pango_fc_font_map_config_changed(map);
        seen = current;
    }
}
#endif

/// Other backends (DirectWrite, CoreText) keep added fonts in each font map, that is, in each thread's own
void addToFontMap(PangoFontMap* map) {
    thread_local const PangoFontMap* filled = nullptr;
    if (filled == map) {
        return;
    }
    filled = map;
    for (const auto& file: shippedFonts()) {
        const auto name = file.u8string();
        GError* error = nullptr;
        bool added = false;
#if PANGO_VERSION_CHECK(1, 56, 0)
        added = pango_font_map_add_font_file(map, char_cast(name.c_str()), &error);
#elif defined(_WIN32)
        added = pango_win32_font_map_add_font_file(map, char_cast(name.c_str()), &error);
#endif
        if (!added) {
            static std::once_flag warned;
            std::call_once(warned, [&] { warnUnusable(file); });
        }
        g_clear_error(&error);
    }
}

}  // namespace

auto xoj::fonts::fontMap() -> PangoFontMap* {
    PangoFontMap* map = pango_cairo_font_map_get_default();
#ifdef XOJ_HAVE_FONTCONFIG
    if (PANGO_IS_FC_FONT_MAP(map)) {
        addToFontconfig(PANGO_FC_FONT_MAP(map));
        return map;
    }
#endif
    addToFontMap(map);
    return map;
}
