#include "ThemePreset.h"

#include <algorithm>  // for sort, transform
#include <cctype>     // for tolower
#include <charconv>   // for from_chars
#include <cstdint>    // for uint32_t
#include <fstream>    // for ifstream, ofstream
#include <sstream>    // for stringstream
#include <string>     // for string
#include <string_view>
#include <system_error>  // for error_code
#include <utility>       // for move

#include <glib.h>

#include "control/settings/PageTemplateSettings.h"
#include "control/settings/Settings.h"
#include "util/PathUtil.h"
#include "util/StringUtils.h"
#include "util/utf8_view.h"

#include "config-dev.h"  // for DEFAULT_PALETTE_FILE

namespace {
constexpr std::string_view HEADER = "xoj/themepreset";
constexpr std::string_view BUILTIN_PREFIX = "builtin:";

auto parseHex(std::string_view s) -> std::optional<Color> {
    if (s.size() != 7 || s[0] != '#') {
        return std::nullopt;
    }
    uint32_t v = 0;
    auto [ptr, ec] = std::from_chars(s.data() + 1, s.data() + s.size(), v, 16);
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        return std::nullopt;
    }
    return Color(0xff000000U | v);
}

auto variantToText(const std::optional<ThemeVariant>& v) -> const char* {
    return v ? themeVariantToString(*v) : "keep";
}

auto sanitizeName(const std::string& name) -> std::string {
    std::string out;
    for (char c: name) {
        out += (c == '\n' || c == '\r') ? ' ' : c;
    }
    return out;
}
}  // namespace

bool ThemePreset::operator==(const ThemePreset& o) const {
    return name == o.name && builtin == o.builtin && betweenPagesColor == o.betweenPagesColor &&
           pageColor == o.pageColor && pageBorderColor == o.pageBorderColor &&
           pageBorderUsesAccent == o.pageBorderUsesAccent && selectionMarkerColor == o.selectionMarkerColor &&
           palette == o.palette && variant == o.variant;
}

namespace ThemePresets {

auto builtinPresets() -> std::vector<ThemePreset> {
    ThemePreset dark;
    dark.name = DARK_ID;
    dark.builtin = true;
    // libadwaita's dark window background (#222226) darkened a little, so the pages (#2e3440) stand out from the
    // between-page area while the canvas still sits below the (lighter) window chrome.
    dark.betweenPagesColor = Color(0xff1b1b1eU);
    dark.pageColor = Color(0xff2e3440U);
    dark.pageBorderColor = Color(0xff99c1f1U);
    dark.pageBorderUsesAccent = true;
    dark.selectionMarkerColor = Color(0xff729fcfU);
    dark.palette = "xournalpp-dark.gpl";
    dark.variant = THEME_VARIANT_FORCE_DARK;

    ThemePreset light;
    light.name = LIGHT_ID;
    light.builtin = true;
    light.betweenPagesColor = Colors::xopp_gainsboro02;
    light.pageColor = Colors::white;
    light.pageBorderColor = Color(0xff3584e4U);
    light.pageBorderUsesAccent = true;
    light.selectionMarkerColor = Colors::xopp_cornflowerblue;
    light.palette = DEFAULT_PALETTE_FILE;
    light.variant = THEME_VARIANT_FORCE_LIGHT;
    return {dark, light};
}

auto paletteToString(const fs::path& path) -> std::string {
    if (path.empty()) {
        return {};
    }
    if (path.is_relative()) {
        return std::string(BUILTIN_PREFIX) + char_cast(path.u8string().c_str());
    }
    if (path.parent_path() == Util::getBuiltInPaletteDirectoryPath()) {
        return std::string(BUILTIN_PREFIX) + char_cast(path.filename().u8string().c_str());
    }
    return char_cast(path.u8string().c_str());
}

auto paletteFromString(const std::string& text) -> fs::path {
    if (text.compare(0, BUILTIN_PREFIX.size(), BUILTIN_PREFIX) == 0) {
        return fs::path(text.substr(BUILTIN_PREFIX.size()));
    }
    return fs::path(xoj::util::utf8(text));
}

auto resolvePalettePath(const ThemePreset& preset) -> fs::path {
    if (preset.palette.empty() || preset.palette.is_absolute()) {
        return preset.palette;
    }
    fs::path builtin = Util::getBuiltInPaletteDirectoryPath() / preset.palette;
    std::error_code ec;
    if (!fs::exists(builtin, ec)) {
        // Not installed next to the application (e.g. a relocated tree): a copy among the user palettes will do
        fs::path custom = Util::getCustomPaletteDirectoryPath() / preset.palette;
        if (fs::exists(custom, ec)) {
            return custom;
        }
    }
    return builtin;
}

auto serialize(const ThemePreset& p) -> std::string {
    std::string s(HEADER);
    s += "\n";
    s += "name=" + sanitizeName(p.name) + "\n";
    s += "betweenPages=" + Util::rgb_to_hex_string(p.betweenPagesColor) + "\n";
    s += "pageColor=" + Util::rgb_to_hex_string(p.pageColor) + "\n";
    s += "pageBorder=" + Util::rgb_to_hex_string(p.pageBorderColor) + "\n";
    s += std::string("pageBorderAccent=") + (p.pageBorderUsesAccent ? "true" : "false") + "\n";
    s += "selectionMarker=" + Util::rgb_to_hex_string(p.selectionMarkerColor) + "\n";
    s += "palette=" + paletteToString(p.palette) + "\n";
    s += std::string("variant=") + variantToText(p.variant) + "\n";
    return s;
}

auto parse(std::string_view text) -> std::optional<ThemePreset> {
    std::stringstream ss{std::string(text)};
    std::string line;
    if (!std::getline(ss, line)) {
        return std::nullopt;
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    if (line != HEADER) {
        return std::nullopt;
    }
    ThemePreset p;
    p.betweenPagesColor = Colors::xopp_gainsboro02;
    p.pageColor = Colors::white;
    p.pageBorderColor = Color(0xff3584e4U);
    p.selectionMarkerColor = Colors::xopp_cornflowerblue;
    p.palette = DEFAULT_PALETTE_FILE;
    bool hasName = false;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        auto pos = line.find('=');
        if (pos == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0, pos);
        const std::string value = line.substr(pos + 1);
        auto color = [&](Color& target) {
            if (auto c = parseHex(value)) {
                target = *c;
            }
        };
        if (key == "name") {
            p.name = value;
            hasName = !value.empty();
        } else if (key == "betweenPages") {
            color(p.betweenPagesColor);
        } else if (key == "pageColor") {
            color(p.pageColor);
        } else if (key == "pageBorder") {
            color(p.pageBorderColor);
        } else if (key == "pageBorderAccent") {
            p.pageBorderUsesAccent = value == "true";
        } else if (key == "selectionMarker") {
            color(p.selectionMarkerColor);
        } else if (key == "palette") {
            p.palette = paletteFromString(value);
        } else if (key == "variant") {
            if (value == "useSystem") {
                p.variant = THEME_VARIANT_USE_SYSTEM;
            } else if (value == "forceLight") {
                p.variant = THEME_VARIANT_FORCE_LIGHT;
            } else if (value == "forceDark") {
                p.variant = THEME_VARIANT_FORCE_DARK;
            } else {
                p.variant = std::nullopt;
            }
        }
    }
    if (!hasName) {
        return std::nullopt;
    }
    return p;
}

auto fileNameFor(const std::string& name) -> std::string {
    static constexpr char HEX[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c: name) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') {
            out += static_cast<char>(c);
        } else if (c >= 'A' && c <= 'Z') {
            // Lower-case, with an escape so "Foo" and "foo" stay distinct on case-insensitive filesystems
            out += '+';
            out += static_cast<char>(c - 'A' + 'a');
        } else {
            out += '%';
            out += HEX[c >> 4U];
            out += HEX[c & 0xfU];
        }
    }
    if (out.empty()) {
        out = "preset";
    }
    return out + ".ini";
}

auto loadUserPresets(const fs::path& dir) -> std::vector<ThemePreset> {
    std::vector<ThemePreset> result;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        return result;
    }
    for (const fs::path& file: Util::listFilesSorted(dir)) {
        if (file.extension() != ".ini") {
            continue;
        }
        std::ifstream in(file, std::ios::binary);
        if (!in) {
            continue;
        }
        std::stringstream buf;
        buf << in.rdbuf();
        if (auto preset = parse(buf.str())) {
            preset->builtin = false;
            result.push_back(std::move(*preset));
        } else {
            g_warning("Ignoring invalid theme preset file %s", char_cast(file.u8string().c_str()));
        }
    }
    std::sort(result.begin(), result.end(), [](const ThemePreset& a, const ThemePreset& b) {
        auto lower = [](std::string s) {
            std::transform(s.begin(), s.end(), s.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s;
        };
        return lower(a.name) < lower(b.name);
    });
    return result;
}

auto saveUserPreset(const fs::path& dir, const ThemePreset& preset) -> bool {
    if (preset.name.empty()) {
        return false;
    }
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::ofstream out(dir / fs::path(xoj::util::utf8(fileNameFor(preset.name))), std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << serialize(preset);
    return static_cast<bool>(out);
}

auto deleteUserPreset(const fs::path& dir, const std::string& name) -> bool {
    std::error_code ec;
    return fs::remove(dir / fs::path(xoj::util::utf8(fileNameFor(name))), ec);
}

auto resolvePageBorder(const ThemePreset& preset, std::optional<Color> accent) -> Color {
    if (preset.pageBorderUsesAccent && accent) {
        return *accent;
    }
    return preset.pageBorderColor;
}

void apply(Settings& settings, const ThemePreset& preset, std::optional<Color> accent, bool applyVariant) {
    settings.transactionStart();
    settings.setBackgroundColor(preset.betweenPagesColor);
    PageTemplateSettings tpl = settings.getPageTemplateSettings();
    tpl.setBackgroundColor(preset.pageColor);
    settings.setPageTemplateSettings(tpl);
    settings.setBorderColor(resolvePageBorder(preset, accent));
    settings.setSelectionColor(preset.selectionMarkerColor);
    if (!preset.palette.empty()) {
        settings.setColorPaletteSetting(resolvePalettePath(preset));
    }
    if (applyVariant && preset.variant) {
        settings.setThemeVariant(*preset.variant);
    }
    settings.setThemePresetName(preset.name);
    settings.transactionEnd();
}

auto fromSettings(Settings& settings, const std::string& name) -> ThemePreset {
    ThemePreset p;
    p.name = name;
    p.builtin = false;
    p.betweenPagesColor = settings.getBackgroundColor();
    p.pageColor = settings.getPageTemplateSettings().getBackgroundColor();
    p.pageBorderColor = settings.getBorderColor();
    p.pageBorderUsesAccent = false;
    p.selectionMarkerColor = settings.getSelectionColor();
    p.palette = settings.getColorPaletteSetting();
    p.variant = settings.getThemeVariant();
    return p;
}

auto matches(Settings& settings, const ThemePreset& preset, std::optional<Color> accent) -> bool {
    return settings.getBackgroundColor() == preset.betweenPagesColor &&
           settings.getPageTemplateSettings().getBackgroundColor() == preset.pageColor &&
           settings.getBorderColor() == resolvePageBorder(preset, accent) &&
           settings.getSelectionColor() == preset.selectionMarkerColor &&
           (preset.palette.empty() || settings.getColorPaletteSetting() == resolvePalettePath(preset)) &&
           (!preset.variant || settings.getThemeVariant() == *preset.variant);
}

}  // namespace ThemePresets
