#include "PluginChoices.h"

#include <algorithm>  // for any_of, find

#include <glib.h>  // for g_utf8_validate

#include "control/settings/Settings.h"  // for Settings, SElement
#include "util/StringUtils.h"           // for StringUtils

namespace xoj::plugin {
namespace {

constexpr const char* DATA = "plugins";
constexpr const char* ON = "on";
constexpr const char* HIDDEN = "buttonsHidden";
constexpr const char* PERMISSIONS = "permissions";
constexpr const char* PROGRAMS = "programs";
constexpr const char* PERMISSIONS_ADOPTED = "permissionsAdopted";

std::string utf8(const fs::path& path) { return std::string(char_cast(path.u8string())); }

bool listHas(const std::string& list, const fs::path& path) {
    for (const std::string& entry: StringUtils::split(list, ',')) {
        if (fs::path(entry) == path) {
            return true;
        }
    }
    return false;
}

bool fitsInAList(const fs::path& path) { return utf8(path).find(',') == std::string::npos; }

/// Settings are XML: a key which is not text cannot be kept there
bool isKey(const std::string& id) { return g_utf8_validate(id.c_str(), -1, nullptr); }

}  // namespace

PluginChoices::PluginChoices(Settings& settings): settings(settings) {}

bool PluginChoices::listsAreOurs() const {
    SElement& data = settings.getCustomElement(DATA);
    std::string enabled;
    std::string disabled;
    std::string hidden;
    return data.getString("enabled", enabled) && data.getString("disabled", disabled) &&
           data.getString(HIDDEN, hidden) && enabled == settings.getPluginEnabled() &&
           disabled == settings.getPluginDisabled() && hidden == settings.getPluginButtonsHidden();
}

bool PluginChoices::stored(const char* kind, const PluginIdentity& plugin, bool& value) const {
    // Only an older version can have changed the lists, and only what it can express
    if (!listsAreOurs() && std::all_of(plugin.copies.begin(), plugin.copies.end(),
                                       [](const PluginCopy& c) { return fitsInAList(c.path); })) {
        return false;
    }
    return settings.getCustomElement(DATA).child(kind).getBool(plugin.id, value);
}

PluginChoice PluginChoices::read(const PluginIdentity& plugin) const {
    PluginChoice choice;
    if (!stored(ON, plugin, choice.on)) {
        // As the versions before: each folder by itself, and the plugin is on if one of them was
        choice.on = std::any_of(plugin.copies.begin(), plugin.copies.end(), [this](const PluginCopy& copy) {
            if (listHas(settings.getPluginDisabled(), copy.path)) {
                return false;
            }
            return copy.onByDefault || listHas(settings.getPluginEnabled(), copy.path);
        });
    }
    if (!stored(HIDDEN, plugin, choice.buttonsHidden)) {
        choice.buttonsHidden = std::any_of(plugin.copies.begin(), plugin.copies.end(), [this](const PluginCopy& copy) {
            return listHas(settings.getPluginButtonsHidden(), copy.path);
        });
    }
    std::string allowed;
    if (settings.getCustomElement(DATA).child(PERMISSIONS).getString(plugin.id, allowed)) {
        choice.allowedPermissions = std::move(allowed);
    }
    SElement& named = settings.getCustomElement(DATA).child(PROGRAMS);
    if (named.attributes().count(plugin.id)) {
        // Something else than a text, written by hand, allows no program: nothing here would allow every one
        std::string programs;
        choice.allowedPrograms = named.getString(plugin.id, programs) ? std::move(programs) : std::string();
    }
    return choice;
}

void PluginChoices::store(const char* kind, const std::string& id, bool value, bool byDefault) {
    if (!isKey(id)) {
        return;
    }
    SElement& choices = settings.getCustomElement(DATA).child(kind);
    // As the lists: a default which changes later applies to who did not choose otherwise
    if (value == byDefault) {
        choices.attributes().erase(id);
    } else {
        choices.setBool(id, value);
    }
}

void PluginChoices::write(const std::vector<std::pair<PluginIdentity, PluginChoice>>& installed) {
    std::string enabled;
    std::string disabled;
    std::string hidden;
    auto add = [](std::string& list, const fs::path& path) { list += (list.empty() ? "" : ",") + utf8(path); };
    SElement& allowedPerms = settings.getCustomElement(DATA).child(PERMISSIONS);
    SElement& allowedPrograms = settings.getCustomElement(DATA).child(PROGRAMS);
    for (const auto& [plugin, choice]: installed) {
        store(ON, plugin.id, choice.on, plugin.copies.front().onByDefault);
        store(HIDDEN, plugin.id, choice.buttonsHidden, false);
        if (isKey(plugin.id)) {
            if (choice.allowedPermissions) {
                allowedPerms.setString(plugin.id, *choice.allowedPermissions);
            } else {
                allowedPerms.attributes().erase(plugin.id);
            }
            if (choice.allowedPrograms) {
                allowedPrograms.setString(plugin.id, *choice.allowedPrograms);
            } else {
                allowedPrograms.attributes().erase(plugin.id);
            }
        }
        for (const PluginCopy& copy: plugin.copies) {
            if (!fitsInAList(copy.path)) {
                continue;
            }
            // An older version runs every folder: none may run if the plugin is off, and the first one if it is on
            const bool first = &copy == &plugin.copies.front();
            if (!choice.on) {
                if (copy.onByDefault) {
                    add(disabled, copy.path);
                }
            } else if (!copy.onByDefault && (first || listHas(settings.getPluginEnabled(), copy.path))) {
                add(enabled, copy.path);
            }
            if (choice.buttonsHidden && first) {
                add(hidden, copy.path);
            }
        }
    }
    settings.setPluginEnabled(enabled);
    settings.setPluginDisabled(disabled);
    settings.setPluginButtonsHidden(hidden);

    SElement& data = settings.getCustomElement(DATA);
    data.setString("enabled", enabled);
    data.setString("disabled", disabled);
    data.setString(HIDDEN, hidden);
    settings.customSettingsChanged(SettingsGroup::None);
}

bool PluginChoices::hasAdoptedPermissions() const {
    bool adopted = false;
    return settings.getCustomElement(DATA).getBool(PERMISSIONS_ADOPTED, adopted) && adopted;
}

void PluginChoices::markPermissionsAdopted() {
    settings.getCustomElement(DATA).setBool(PERMISSIONS_ADOPTED, true);
    settings.customSettingsChanged(SettingsGroup::None);
}

}  // namespace xoj::plugin
