#include "PluginSettings.h"

#include <utility>  // for move

#include "control/settings/Settings.h"  // for Settings, SElement, SAttribute
#include "util/StringUtils.h"           // for StringUtils

namespace xoj::plugin {
namespace {

constexpr const char* DATA = "pluginSettings";

/// The settings of the plugin, or nullptr: reading must not add anything to the file
SElement* find(Settings& settings, const std::string& plugin) {
    auto& plugins = settings.getCustomElement(DATA).children();
    const auto it = plugins.find(plugin);
    return it == plugins.end() ? nullptr : &it->second;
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
    settings.customSettingsChanged(SettingsGroup::None);
    return true;
}

}  // namespace xoj::plugin
