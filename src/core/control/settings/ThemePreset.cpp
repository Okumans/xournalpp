#include "ThemePreset.h"

#include <algorithm>  // for sort, transform, any_of, all_of
#include <array>
#include <cctype>    // for tolower
#include <charconv>  // for from_chars
#include <cstdint>   // for uint32_t
#include <fstream>   // for ifstream, ofstream
#include <optional>
#include <sstream>  // for stringstream
#include <string>   // for string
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
constexpr const char* VARIANT_KEEP = "keep";  ///< variant text of a preset that leaves the variant alone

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

/// Signed integer percent, clamped to -100..100
auto parsePercent(std::string_view s) -> std::optional<int> {
    int v = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (s.empty() || ec != std::errc{} || ptr != s.data() + s.size()) {
        return std::nullopt;
    }
    return std::clamp(v, -100, 100);
}

auto sanitizeName(const std::string& name) -> std::string {
    std::string out;
    for (char c: name) {
        out += (c == '\n' || c == '\r') ? ' ' : c;
    }
    return out;
}
}  // namespace

namespace ThemePresets {
auto ColorField::value(ThemePreset& preset) const -> Color& { return role ? preset.role(*role).color : preset.*member; }
auto ColorField::value(const ThemePreset& preset) const -> const Color& {
    return role ? preset.role(*role).color : preset.*member;
}
auto ColorField::accent(ThemePreset& preset) const -> AccentRule* {
    return role && followsAccent() ? &preset.role(*role).accent : nullptr;
}
auto ColorField::accent(const ThemePreset& preset) const -> const AccentRule* {
    return role && followsAccent() ? &preset.role(*role).accent : nullptr;
}
auto ColorField::get(Settings& settings) const -> Color {
    if (role) {
        return settings.getCanvasColor(*role);
    }
    return member == &ThemePreset::betweenPagesColor ? settings.getBackgroundColor() :
                                                       settings.getPageTemplateSettings().getBackgroundColor();
}
void ColorField::set(Settings& settings, Color color) const {
    if (role) {
        settings.setCanvasColor(*role, color);
    } else if (member == &ThemePreset::betweenPagesColor) {
        settings.setBackgroundColor(color);
    } else {
        PageTemplateSettings tpl = settings.getPageTemplateSettings();
        tpl.setBackgroundColor(color);
        settings.setPageTemplateSettings(tpl);
    }
}

namespace {
auto makeColorFields() -> std::vector<ColorField> {
    std::vector<ColorField> fields;
    fields.push_back({"betweenPages", std::nullopt, &ThemePreset::betweenPagesColor, "colorBackground", {}, {}});
    fields.push_back({"pageColor", std::nullopt, &ThemePreset::pageColor, nullptr, {}, {}});
    for (const CanvasRoleSpec& spec: CANVAS_ROLES) {
        const std::string key(spec.key);
        fields.push_back({key, spec.role, nullptr, spec.widgetId, key + "Accent", key + "AccentShade"});
    }
    return fields;
}
}  // namespace

const std::vector<ColorField> COLOR_FIELDS = makeColorFields();
}  // namespace ThemePresets

namespace ThemePresets {

auto builtinPresets() -> std::vector<ThemePreset> {
    ThemePreset dark;
    dark.name = DARK_ID;
    dark.builtin = true;
    // libadwaita's dark window background (#222226) darkened a little, so the pages (#333333) stand out from the
    // between-page area while the canvas still sits below the (lighter) window chrome.
    dark.betweenPagesColor = Color(0xff1b1b1eU);
    dark.pageColor = Color(0xff333333U);
    // Strokes and borders use the accent darkened, so they frame the dark page instead of glowing around it.
    // Fills keep the alpha of the role (CanvasRoleSpec::fillAlpha).
    dark.role(CanvasRole::PageBorder) = {Color(0xff99c1f1U), {true, -20}};
    dark.role(CanvasRole::Selection) = {Color(0xff729fcfU), {true, -20}};
    dark.role(CanvasRole::SearchHit) = {Color(0xff729fcfU), {true, -20}};
    dark.role(CanvasRole::SearchHitActive) = {Colors::lawngreen, {}};  // must stand out from the accent-tinted hits
    dark.role(CanvasRole::LinkHighlight) = {Color(0xff729fcfU), {true, -20}};
    dark.role(CanvasRole::TextSelection) = {Color(0xff729fcfU), {true, -20}};
    dark.role(CanvasRole::SelectionAction) = {Color(0xffe01b24U), {}};  // libadwaita's destructive color (dark)
    dark.role(CanvasRole::BindTarget) = {Color(0xff729fcfU), {true, -20}};
    dark.palette = "xournalpp-dark.gpl";
    dark.variant = THEME_VARIANT_FORCE_DARK;

    ThemePreset light;
    light.name = LIGHT_ID;
    light.builtin = true;
    light.betweenPagesColor = CanvasColors::BACKGROUND;
    light.pageColor = Colors::white;
    light.role(CanvasRole::PageBorder) = {CanvasColors::PAGE_BORDER, {true, 0}};
    light.role(CanvasRole::Selection) = {Colors::xopp_cornflowerblue, {true, 0}};
    light.role(CanvasRole::SearchHit) = {Colors::xopp_cornflowerblue, {true, 0}};
    light.role(CanvasRole::SearchHitActive) = {Colors::lawngreen, {}};
    light.role(CanvasRole::LinkHighlight) = {Colors::xopp_cornflowerblue, {true, 0}};
    light.role(CanvasRole::TextSelection) = {Colors::xopp_cornflowerblue, {true, 0}};
    light.role(CanvasRole::SelectionAction) = {Color(0xffc01c28U), {}};  // libadwaita's destructive color (light)
    light.role(CanvasRole::BindTarget) = {Colors::xopp_cornflowerblue, {true, 0}};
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
    for (const ColorField& f: COLOR_FIELDS) {
        s += f.key + "=" + Util::rgb_to_hex_string(f.value(p)) + "\n";
        if (const AccentRule* rule = f.accent(p)) {
            s += f.accentKey + "=" + (rule->use ? "true" : "false") + "\n";
            s += f.accentShadeKey + "=" + std::to_string(rule->shade) + "\n";
        }
    }
    s += "palette=" + paletteToString(p.palette) + "\n";
    s += std::string("variant=") + (p.variant ? themeVariantToString(*p.variant) : VARIANT_KEEP) + "\n";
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
    // Keys missing from the file default to the Light preset (one source of truth), except that a missing variant
    // keeps the current one and a missing accent flag means "no accent"
    ThemePreset p = builtinPresets()[1];
    p.builtin = false;
    p.variant = std::nullopt;
    for (const ColorField& f: COLOR_FIELDS) {
        if (AccentRule* rule = f.accent(p)) {
            *rule = AccentRule{};
        }
    }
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
        if (key == "name") {
            p.name = value;
            hasName = !value.empty();
        } else if (key == "palette") {
            p.palette = paletteFromString(value);
        } else if (key == "variant") {
            p.variant = value == VARIANT_KEEP ? std::nullopt : std::optional(themeVariantFromString(value));
        } else {
            for (const ColorField& f: COLOR_FIELDS) {
                if (key == f.key) {
                    if (auto c = parseHex(value)) {
                        f.value(p) = *c;
                    }
                } else if (AccentRule* rule = f.accent(p); rule && key == f.accentKey) {
                    rule->use = value == "true";
                } else if (rule && key == f.accentShadeKey) {
                    if (auto shade = parsePercent(value)) {
                        rule->shade = *shade;
                    }
                }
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

auto userPresetDir() -> fs::path { return Util::getConfigSubfolder("themes"); }

auto allPresets(const fs::path& dir) -> std::vector<ThemePreset> {
    std::vector<ThemePreset> presets = builtinPresets();
    for (auto& p: loadUserPresets(dir)) {
        presets.push_back(std::move(p));
    }
    return presets;
}

auto findPreset(const std::string& name, const fs::path& dir) -> std::optional<ThemePreset> {
    for (auto& p: allPresets(dir)) {
        if (p.name == name) {
            return std::move(p);
        }
    }
    return std::nullopt;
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

auto resolveColor(const ColorField& field, const ThemePreset& preset, std::optional<Color> accent) -> Color {
    const AccentRule* rule = field.accent(preset);
    return CanvasColors::resolve({field.value(preset), rule ? *rule : AccentRule{}}, accent);
}

auto resolveRole(const ThemePreset& preset, CanvasRole role, std::optional<Color> accent) -> Color {
    return CanvasColors::resolve(preset.role(role), accent);
}

auto usesAccent(const ThemePreset& preset) -> bool {
    return std::any_of(COLOR_FIELDS.begin(), COLOR_FIELDS.end(), [&](const ColorField& f) {
        const AccentRule* rule = f.accent(preset);
        return rule && rule->use;
    });
}

void apply(Settings& settings, const ThemePreset& preset, std::optional<Color> accent, bool applyVariant) {
    settings.transactionStart();
    for (const ColorField& f: COLOR_FIELDS) {
        f.set(settings, resolveColor(f, preset, accent));
    }
    if (!preset.palette.empty()) {
        settings.setColorPaletteSetting(resolvePalettePath(preset));
    }
    if (applyVariant && preset.variant) {
        settings.setThemeVariant(*preset.variant);
    }
    settings.setThemePresetName(preset.name);
    settings.transactionEnd();
}

void applyAccent(Settings& settings, const ThemePreset& preset, std::optional<Color> accent) {
    settings.transactionStart();
    for (const ColorField& f: COLOR_FIELDS) {
        const AccentRule* rule = f.accent(preset);
        if (rule && rule->use) {
            f.set(settings, resolveColor(f, preset, accent));
        }
    }
    settings.transactionEnd();
}

auto fromSettings(Settings& settings, const std::string& name) -> ThemePreset {
    ThemePreset p;
    p.name = name;
    p.builtin = false;
    for (const ColorField& f: COLOR_FIELDS) {
        f.value(p) = f.get(settings);
    }
    p.palette = settings.getColorPaletteSetting();
    p.variant = settings.getThemeVariant();
    return p;
}

auto matches(const ThemePreset& look, const ThemePreset& preset, std::optional<Color> accent) -> bool {
    return std::all_of(COLOR_FIELDS.begin(), COLOR_FIELDS.end(),
                       [&](const ColorField& f) {
                           return resolveColor(f, look, accent) == resolveColor(f, preset, accent);
                       }) &&
           (preset.palette.empty() || look.palette == resolvePalettePath(preset)) &&
           (!preset.variant || look.variant == preset.variant);
}

}  // namespace ThemePresets
