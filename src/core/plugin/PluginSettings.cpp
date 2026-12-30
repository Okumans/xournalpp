#include "PluginSettings.h"

#include <utility>  // for move

#include "control/settings/Settings.h"  // for Settings, SElement, SAttribute
#include "gui/form/Field.h"             // for find
#include "util/Json.h"                  // for parse, write
#include "util/StringUtils.h"           // for StringUtils, char_cast

namespace json = xoj::json;

namespace xoj::plugin {
namespace {

constexpr const char* DATA = "pluginSettings";
/// Beside the settings: here no script can write. For each setting the path and the file which it was
constexpr const char* PICKED = "pluginPickedFiles";

/// The settings of the plugin, or nullptr: reading must not add anything to the file
SElement* find(Settings& settings, const std::string& plugin, const char* data = DATA) {
    auto& plugins = settings.getCustomElement(data).children();
    const auto it = plugins.find(plugin);
    return it == plugins.end() ? nullptr : &it->second;
}

std::optional<std::string> textOf(const json::Value& value) {
    const auto* text = std::get_if<std::string>(&value.data);
    return text ? std::optional(*text) : std::nullopt;
}

/// A file name as a note: as it is, or {base64 = ...} for one which cannot stand in the settings file
std::optional<std::string> noteOf(const json::Value& path, const std::string& real) {
    const auto plain = json::write({json::Array{path, {real}}});
    if (plain && StringUtils::isXmlSafe(*plain)) {
        return plain;
    }
    gchar* bytes = g_base64_encode(reinterpret_cast<const guchar*>(real.data()), real.size());
    const auto encoded = json::write({json::Array{path, {json::Object{{"base64", {std::string(bytes)}}}}}});
    g_free(bytes);
    return encoded && StringUtils::isXmlSafe(*encoded) ? encoded : std::nullopt;
}

/// The file name of a note
std::optional<std::string> realOf(const json::Value& note) {
    const auto* table = std::get_if<json::Object>(&note.data);
    if (!table) {
        return textOf(note);
    }
    const auto* bytes = xoj::form::find(*table, "base64");
    const auto text = bytes ? textOf(*bytes) : std::nullopt;
    if (!text) {
        return std::nullopt;
    }
    gsize length = 0;
    guchar* decoded = g_base64_decode(text->c_str(), &length);
    std::string result(reinterpret_cast<const char*>(decoded), length);
    g_free(decoded);
    return result;
}

}  // namespace

PluginSettings::PluginSettings(Settings& settings, std::string plugin): settings(settings), plugin(std::move(plugin)) {}

bool PluginSettings::isName(std::string_view name) {
    return !name.empty() && name.size() <= MAX_NAME_BYTES && StringUtils::isXmlSafe(name);
}

std::optional<std::string> PluginSettings::get(const std::string& name) const {
    SElement* own = find(settings, plugin);
    if (!own) {
        return std::nullopt;
    }
    const auto it = own->attributes().find(name);
    if (it == own->attributes().end()) {
        return std::nullopt;
    }
    return it->second.type == ATTRIBUTE_TYPE_STRING ? it->second.sValue : std::string();
}

std::vector<std::string> PluginSettings::names() const {
    std::vector<std::string> names;
    if (SElement* own = find(settings, plugin)) {
        for (const auto& [name, value]: own->attributes()) {
            names.push_back(name);
        }
    }
    return names;
}

auto PluginSettings::set(const std::string& name, const std::string& value) -> Result {
    // The id of a plugin without "id=" is the name of its folder, which can be anything
    if (!StringUtils::isXmlSafe(plugin)) {
        return Result::BAD_PLUGIN_ID;
    }
    const auto old = get(name);
    if (old == value) {
        return Result::UNCHANGED;
    }
    size_t total = 0;
    if (SElement* own = find(settings, plugin)) {
        for (const auto& [key, attribute]: own->attributes()) {
            total += key.size() + attribute.sValue.size();
        }
    }
    const size_t before = old ? name.size() + old->size() : 0;
    const size_t after = name.size() + value.size();
    // A file which was edited by hand may hold more already: then it must not grow
    if (value.size() > MAX_VALUE_BYTES || (total - before + after > MAX_TOTAL_BYTES && after > before)) {
        return Result::TOO_LARGE;
    }
    settings.getCustomElement(DATA).child(plugin).setString(name, value);
    forgetPicked(name);
    settings.customSettingsChanged(SettingsGroup::None);
    return Result::CHANGED;
}

bool PluginSettings::remove(const std::string& name) {
    SElement* own = find(settings, plugin);
    if (!own || own->attributes().erase(name) == 0) {
        return false;
    }
    if (own->attributes().empty() && own->children().empty()) {
        settings.getCustomElement(DATA).children().erase(plugin);
    }
    forgetPicked(name);
    settings.customSettingsChanged(SettingsGroup::None);
    return true;
}

void PluginSettings::forgetPicked(const std::string& name) {
    SElement* own = find(settings, plugin, PICKED);
    if (own && own->attributes().erase(name) != 0 && own->attributes().empty()) {
        settings.getCustomElement(PICKED).children().erase(plugin);
    }
}

void PluginSettings::notePicked(const std::string& name, const fs::path& real) {
    const auto value = get(name);
    const auto path = value ? json::parse(*value) : std::nullopt;
    // Behind a link there may be a name which is no text: see noteOf()
    const auto note = path ? noteOf(*path, std::string(char_cast(real.u8string().c_str()))) : std::nullopt;
    if (note) {
        settings.getCustomElement(PICKED).child(plugin).setString(name, *note);
        settings.customSettingsChanged(SettingsGroup::None);
    }
}

std::optional<fs::path> PluginSettings::getPicked(const std::string& name, const std::string& path) const {
    SElement* own = find(settings, plugin, PICKED);
    const auto value = own ? get(name) : std::nullopt;
    // The setting may have been changed by a version of the program which knows no notes
    if (!value || textOf(json::parse(*value).value_or(json::Value{})) != path) {
        return std::nullopt;
    }
    const auto it = own->attributes().find(name);
    if (it == own->attributes().end()) {
        return std::nullopt;
    }
    const auto note = json::parse(it->second.sValue);
    const auto* parts = note ? std::get_if<json::Array>(&note->data) : nullptr;
    if (!parts || parts->size() != 2 || textOf((*parts)[0]) != path) {
        return std::nullopt;
    }
    const auto real = realOf((*parts)[1]);
    return real ? std::optional(fs::path(std::u8string(real->begin(), real->end()))) : std::nullopt;
}

}  // namespace xoj::plugin
