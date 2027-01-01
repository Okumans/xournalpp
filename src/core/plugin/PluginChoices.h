/*
 * Xournal++
 *
 * What the user chose in the plugin manager, as the settings keep it
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional
#include <string>    // for string
#include <utility>   // for pair
#include <vector>    // for vector

#include "filesystem.h"  // for path

class Settings;

namespace xoj::plugin {

/// A folder which has a plugin
struct PluginCopy {
    fs::path path;
    bool onByDefault = false;
};

/// A plugin by its id. The first copy is the one which runs; the others are hidden by it
struct PluginIdentity {
    std::string id;
    std::vector<PluginCopy> copies;
};

/// What the user chose for a plugin
struct PluginChoice {
    bool on = false;
    bool buttonsHidden = false;
    /// Serialized PermissionSet allowed by the user (or recorded on first start); empty string means none
    std::optional<std::string> allowedPermissions;
    /// The programs which were named when `processes` was allowed. Nothing: any program was
    std::optional<std::string> allowedPrograms;
};

/**
 * The choices of the user, by the id of the plugin, in the <data> tree "plugins" of the settings.
 *
 * Older versions keep lists of the folders, split at commas, and only those which differ from the default. The lists
 * are read for a plugin without a choice and are still written. A list which is not the one written here has been
 * changed by an older version, and then it counts, except for folders which it cannot express (with a comma).
 */
class PluginChoices {
public:
    explicit PluginChoices(Settings& settings);

    PluginChoice read(const PluginIdentity& plugin) const;

    /// Writes the choices of all `installed` plugins. Those of plugins which are not installed stay
    void write(const std::vector<std::pair<PluginIdentity, PluginChoice>>& installed);

    /// Whether the choices of an older version (plugins already on before permissions existed) were taken over
    bool hasAdoptedPermissions() const;
    void markPermissionsAdopted();

private:
    /// Whether the lists in the settings are still those which were written here
    bool listsAreOurs() const;
    /// The choice of this kind, if there is one which counts
    bool stored(const char* kind, const PluginIdentity& plugin, bool& value) const;
    void store(const char* kind, const std::string& id, bool value, bool byDefault);

    Settings& settings;
};

}  // namespace xoj::plugin
