/*
 * Xournal++
 *
 * Permissions declared by a plugin, and the single place where missing ones are enforced
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include "enums/Action.enum.h"  // for Action

#include "filesystem.h"  // for path

extern "C" {
#include <lua.h>  // for lua_State
}

class Control;
class Plugin;

namespace xoj::plugin {

/// What a plugin can ask for under [plugin] permissions= in plugin.ini
enum class Permission : uint8_t {
    NONE = 0,
    FILES = 1 << 0,       ///< Read and write files outside the plugin's own folder
    PROCESSES = 1 << 1,   ///< Run other programs
    EDIT = 1 << 2,        ///< Change the document when the user did not ask
    EVERYTHING = 1 << 3,  ///< Full Lua libraries and API (including debug, binary chunks, C modules)
};

constexpr Permission operator|(Permission a, Permission b) {
    return static_cast<Permission>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
}

constexpr Permission operator&(Permission a, Permission b) {
    return static_cast<Permission>(static_cast<uint8_t>(a) & static_cast<uint8_t>(b));
}

constexpr Permission& operator|=(Permission& a, Permission b) {
    a = a | b;
    return a;
}

constexpr bool hasAny(Permission mask, Permission flag) { return (mask & flag) != Permission::NONE; }

/// One entry in the single table describing each permission
struct PermissionInfo {
    Permission permission;
    const char* name;          ///< Name in plugin.ini (not translated)
    const char* shortLabel;    ///< Compact label for the plugin manager row (N_)
    const char* questionLine;  ///< Plain-English line for the question dialog and details (N_)
    const char* iconName;      ///< Symbolic icon name for the question dialog
};

/// The single table of known permissions, in display order
const std::array<PermissionInfo, 4>& permissionTable();

/// The permissions declared by a plugin (or stored as allowed)
class PermissionSet final {
public:
    /// Parses the raw value of permissions= from plugin.ini. nullptr (key missing) counts as everything (unlisted).
    /// And of programs=, which limits what `processes` allows. nullptr (key missing) is no limit. environment= names the
    /// variables which a plugin with programs= may set for them; it is shown, and never asked about
    static PermissionSet parse(const char* raw, const char* rawPrograms = nullptr,
                               const char* rawEnvironment = nullptr);
    /// With more names, or longer ones, the question could not show what is allowed
    static constexpr size_t MAX_PROGRAMS = 12;
    static constexpr size_t MAX_PROGRAM_NAME = 64;
    static PermissionSet unlisted();
    static PermissionSet empty();
    static PermissionSet fromMask(Permission mask);
    static PermissionSet fromStored(const std::string& stored,
                                    const std::optional<std::string>& programs = std::nullopt);

    /// Effective check: EVERYTHING grants every permission
    bool has(Permission required) const;
    bool isEmpty() const { return mask == Permission::NONE; }
    bool isUnlisted() const { return unlistedFlag; }
    bool isEverything() const { return hasAny(mask, Permission::EVERYTHING); }
    Permission rawMask() const { return mask; }

    /// Whether everything this set grants is also granted by `allowed`
    bool isSubsetOf(const PermissionSet& allowed) const;
    /// Permissions present in this set that are missing from `allowed`
    PermissionSet addedOver(const PermissionSet& allowed) const;

    const std::vector<std::string>& unknownNames() const { return unknown; }

    /// Why a plugin with this programs= line must not start, translated, or empty
    std::string programsProblem() const;
    /// What environment= names
    const std::vector<std::string>& getEnvironment() const { return environment; }

    /// Whether only the programs of getPrograms() can be started. With `everything` programs= only informs
    bool limitsPrograms() const { return programs.has_value() && !isEverything(); }
    /// What programs= names. Only if limitsPrograms()
    const std::vector<std::string>& getPrograms() const { return *programs; }
    /// The names for the settings, nothing if any program is allowed or none at all
    std::optional<std::string> serializePrograms() const;

    /// Canonical comma-separated string for settings.xml ("", "files,processes", "everything")
    std::string serialize() const;

    /// Compact summary for the collapsed plugin manager row
    std::string describeShort() const;
    /// The line of the question for this permission, which for `processes` names the programs, one on each line
    std::string questionLine(const PermissionInfo& info) const;
    /// A warning which belongs to this line, or empty
    std::string questionNote(const PermissionInfo& info) const;
    /// For what a plugin asks for in addition: describeShort() with the names of the programs, or "any program"
    std::string describeAdded() const;
    /// One plain-English line per granted specific permission (files, processes, edit)
    std::vector<std::string> describeLines() const;
    /// Multi-line plain-English summary for the expanded details row
    std::string describeDetails() const;
    /// Warning for what is wrong under permissions= and programs=, or empty
    std::string describeUnknownWarning() const;

    bool sameGrant(const PermissionSet& other) const;

private:
    Permission mask = Permission::NONE;
    bool unlistedFlag = false;
    std::vector<std::string> unknown;
    std::optional<std::vector<std::string>> programs;  ///< Nothing: programs= is not there
    std::vector<std::string> badPrograms;              ///< Entries of programs= which are no names
    std::vector<std::string> environment;
    bool tooManyPrograms = false;
    bool tooLongName = false;
    bool nowAnyProgram = false;  ///< Of addedOver(): the names were a limit which is gone
};

/// Result of checking a path against the plugin's own folder
enum class PathCheck {
    INSIDE,   ///< Existing regular file strictly inside the plugin's canonical folder
    OUTSIDE,  ///< Points outside the plugin's canonical folder (via .., absolute path or symlink)
    MISSING,  ///< Inside the plugin's folder, but does not exist or is not a regular file
};

/**
 * Resolves `given` (relative to `pluginRoot`, or absolute if `allowAbsoluteInside` is true) and checks that the
 * canonical target lies strictly inside the canonical `pluginRoot` and is a regular file.
 * Returns the canonical path on PathCheck::INSIDE, std::nullopt otherwise.
 */
std::optional<fs::path> resolveInsidePluginFolder(const fs::path& pluginRoot, const fs::path& given,
                                                  PathCheck* status = nullptr, bool allowAbsoluteInside = true);

/**
 * Opens the Lua standard libraries according to the plugin's permissions, strips or wraps restricted functions and
 * sets up package.path / package.searchers / package.searchpath in one place.
 * Must be called after `Xournalpp_Plugin` is stored in the Lua registry.
 */
void openRestrictedLibraries(lua_State* L, const Plugin& plugin);

/// Raises a Lua error naming the missing permission and the plugin.ini line. No C++ objects may be alive in the caller.
[[noreturn]] void raisePermissionError(lua_State* L, Permission missing, const char* what);

/**
 * Checks whether the current Lua call has every bit in `required`.
 * For Permission::EDIT, a call started by the user (or an answer to a dialog opened by one) is allowed without `edit`.
 * Raises a Lua error if a permission is missing. No C++ objects may be alive in the caller.
 */
void requirePermission(lua_State* L, Permission required, const char* what);

/**
 * Checks the permissions needed to trigger built-in `action` from a Lua script:
 * - Actions with ActionProperties::requiresUserAction (e.g. AUDIO_RECORD) need `everything` unless the user asked.
 * - Actions that edit the open document (or an active selection / open text editor) need `edit` unless the user asked.
 * Raises a Lua error if a permission is missing. No C++ objects may be alive in the caller.
 */
void requireActionPermission(lua_State* L, const Control* control, Action action, const char* what);

/**
 * Tracks whether the active Lua call chain on this thread was started by the user and whether every caller in the
 * chain is allowed to edit the document.
 */
class PluginCallScope final {
public:
    PluginCallScope(const Control* control, const Plugin& plugin, bool userAsked);
    ~PluginCallScope();
    PluginCallScope(const PluginCallScope&) = delete;
    PluginCallScope& operator=(const PluginCallScope&) = delete;

    /// Whether the active call chain for `control` was started by a user action (click, key, command)
    static bool isUserCallActive(const Control* control);
    /// Whether `plugin` may edit the document right now (user-asked chain, or every caller in the chain has `edit`)
    static bool canEditDocument(const Control* control, const Plugin& plugin);
    /// Whether `plugin` may run a user-only action right now (user-asked chain, or every caller has `everything`)
    static bool canRunUserAction(const Control* control, const Plugin& plugin);
    /// Whether the running chain may record a place for "Back". Only a chain which the user started may, and it may
    /// once: a script which scrolls in a loop, or from a timer, does not push the places of the user out of the history
    static bool takeBackPlace(const Control* control);

private:
    const Control* control;
    bool active = false;
};

}  // namespace xoj::plugin

#endif
