/*
 * Xournal++
 *
 * The settings which a plugin stores for itself
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>      // for size_t
#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

#include "filesystem.h"  // for path

class Settings;

namespace xoj::plugin {

/**
 * One text for each name, kept in settings.xml as `<data name="pluginSettings"><data name="(id of the plugin)">`. What
 * belongs to a plugin which is not installed or switched off stays there. The text is what the API of the plugins makes
 * of a value (JSON); here it is not looked into, so that a broken one is kept until the plugin writes something else.
 *
 * A change is saved as all settings are: a moment later, once for all changes, and before the program ends.
 */
class PluginSettings {
public:
    static constexpr size_t MAX_NAME_BYTES = 128;
    static constexpr size_t MAX_VALUE_BYTES = 64 * 1024;
    /// Names and values of one plugin together
    static constexpr size_t MAX_TOTAL_BYTES = 1024 * 1024;

    PluginSettings(Settings& settings, std::string plugin);

    /// Whether the name can be kept: not empty, short enough and text which XML allows
    static bool isName(std::string_view name);

    /// Nothing if there is no such setting; an empty text if it is not stored as a text
    std::optional<std::string> get(const std::string& name) const;

    /// Sorted
    std::vector<std::string> names() const;

    enum class Result { CHANGED, UNCHANGED, TOO_LARGE, BAD_PLUGIN_ID };
    Result set(const std::string& name, const std::string& value);

    /**
     * Notes that the user picked the file which this setting has as its value. A script cannot do that. The note goes
     * when the setting changes.
     * @param real the file without links
     */
    void notePicked(const std::string& name, const fs::path& real);
    /// What was noted, if the value of the setting is still this path
    std::optional<fs::path> getPicked(const std::string& name, const std::string& path) const;

    /// @return whether there was one
    bool remove(const std::string& name);

private:
    void forgetPicked(const std::string& name);

    Settings& settings;
    std::string plugin;
};

}  // namespace xoj::plugin
