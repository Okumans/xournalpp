#include "PluginPermissions.h"

#ifdef ENABLE_PLUGINS

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "control/actions/ActionDatabase.h"
#include "process/ProgramRules.h"
#include "util/PathUtil.h"
#include "util/StringUtils.h"
#include "util/i18n.h"

#include "Plugin.h"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <luaconf.h>
#include <lualib.h>
}

namespace xoj::plugin {
namespace {

constexpr std::array<PermissionInfo, 4> PERMISSION_TABLE = {{
        {Permission::FILES, "files", N_("Files"), N_("Read and write your files"), "folder-symbolic"},
        {Permission::PROCESSES, "processes", N_("Programs"), N_("Run other programs"), "utilities-terminal-symbolic"},
        {Permission::EDIT, "edit", N_("Edit document"), N_("Change the document by itself"), "document-edit-symbolic"},
        {Permission::EVERYTHING, "everything", N_("Everything"), N_("Everything you can do"),
         "dialog-warning-symbolic"},
}};

/// Standard Lua libraries and the permission each needs to be opened at all
struct StdlibRule {
    const char* name;
    lua_CFunction open;
    Permission required;
};

constexpr std::array<StdlibRule, 10> STDLIB_RULES = {{
        {"_G", luaopen_base, Permission::NONE},
        {"package", luaopen_package, Permission::NONE},
        {"coroutine", luaopen_coroutine, Permission::NONE},
        {"string", luaopen_string, Permission::NONE},
        {"utf8", luaopen_utf8, Permission::NONE},
        {"table", luaopen_table, Permission::NONE},
        {"math", luaopen_math, Permission::NONE},
        {"io", luaopen_io, Permission::NONE},
        {"os", luaopen_os, Permission::NONE},
        {"debug", luaopen_debug, Permission::EVERYTHING},
}};

/// Members removed from standard Lua libraries when the required permission is absent
struct StdlibMemberRule {
    const char* table;
    const char* member;
    Permission required;
};

constexpr std::array<StdlibMemberRule, 14> STDLIB_MEMBER_RULES = {{
        {"os", "execute", Permission::PROCESSES},
        {"io", "popen", Permission::PROCESSES},
        {"io", "open", Permission::FILES},
        {"io", "input", Permission::FILES},
        {"io", "output", Permission::FILES},
        {"io", "lines", Permission::FILES},
        {"io", "tmpfile", Permission::FILES},
        {"os", "remove", Permission::FILES},
        {"os", "rename", Permission::FILES},
        {"os", "tmpname", Permission::FILES},
        {"os", "exit", Permission::EVERYTHING},
        {"os", "setlocale", Permission::EVERYTHING},  // For the whole program, which needs numbers in the "C" locale
        {"package", "loadlib", Permission::EVERYTHING},
        {"string", "dump", Permission::EVERYTHING},
}};

const char* permissionName(Permission perm) {
    for (const auto& info: PERMISSION_TABLE) {
        if (info.permission == perm) {
            return info.name;
        }
    }
    return "everything";
}

std::string joined(const std::vector<std::string>& names, const char* separator = ", ") {
    std::string out;
    for (const auto& name: names) {
        out += (out.empty() ? "" : separator) + name;
    }
    return out;
}

bool isStrictlyInside(const fs::path& canonicalRoot, const fs::path& canonicalTarget) {
    auto rootIt = canonicalRoot.begin();
    auto targetIt = canonicalTarget.begin();
    for (; rootIt != canonicalRoot.end(); ++rootIt) {
        if (rootIt->empty()) {
            continue;
        }
        while (targetIt != canonicalTarget.end() && targetIt->empty()) {
            ++targetIt;
        }
        if (targetIt == canonicalTarget.end() || *rootIt != *targetIt) {
            return false;
        }
        ++targetIt;
    }
    while (targetIt != canonicalTarget.end() && targetIt->empty()) {
        ++targetIt;
    }
    return targetIt != canonicalTarget.end();
}

/// Searches a Lua package.path template string; when `restrictToPluginFolder` is true, only matches files inside it.
std::optional<fs::path> searchLuaPath(const std::string& name, const std::string& pathTemplates, const std::string& sep,
                                      const std::string& rep, const fs::path& pluginRoot, bool restrictToPluginFolder,
                                      std::string& errorReport) {
    std::string fileName = name;
    if (!sep.empty()) {
        size_t pos = 0;
        while ((pos = fileName.find(sep, pos)) != std::string::npos) {
            fileName.replace(pos, sep.size(), rep);
            pos += rep.size();
        }
    }

    errorReport.clear();
    size_t start = 0;
    while (start <= pathTemplates.size()) {
        const size_t sepPos = pathTemplates.find(LUA_PATH_SEP[0], start);
        const std::string_view tmpl = sepPos == std::string::npos ?
                                              std::string_view(pathTemplates).substr(start) :
                                              std::string_view(pathTemplates).substr(start, sepPos - start);
        if (!tmpl.empty()) {
            std::string candidateStr;
            candidateStr.reserve(tmpl.size() + fileName.size());
            for (const char c: tmpl) {
                if (c == LUA_PATH_MARK[0]) {
                    candidateStr += fileName;
                } else {
                    candidateStr += c;
                }
            }
            const fs::path candidate = Util::fromGFilename(candidateStr.c_str());
            if (restrictToPluginFolder) {
                PathCheck check = PathCheck::MISSING;
                if (auto resolved = resolveInsidePluginFolder(pluginRoot, candidate, &check, true)) {
                    return resolved;
                }
            } else {
                std::error_code ec;
                if (fs::is_regular_file(candidate, ec) && !ec) {
                    return candidate;
                }
            }
            errorReport += "\n\tno file '" + candidateStr + "'";
        }
        if (sepPos == std::string::npos) {
            break;
        }
        start = sepPos + 1;
    }
    return std::nullopt;
}

/// Catches C++ exceptions so none crosses the C frames of Lua, while preserving any closure upvalues of `Fn`.
template <lua_CFunction Fn>
int guardedStdlib(lua_State* L) {
    try {
        return Fn(L);
    } catch (const std::exception& e) {
        lua_pushstring(L, e.what());
    }
    return lua_error(L);  // Outside the handler: it does not return
}

enum class ScriptFileResult {
    READY,    ///< Resolved path (or nil for stdin) pushed onto top of Lua stack
    MISSING,  ///< File does not exist inside the plugin folder; `filenameOut` is the original Lua string
};

/// Validates arg 1 of loadfile()/dofile(), enforces the `files` permission, and pushes the load target on `L`.
ScriptFileResult resolveScriptFileArg(lua_State* L, const char* funcName, const char* noFilenameWhat,
                                      const char* outsideWhat, const char*& filenameOut) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    const bool hasFiles = plugin->hasPermission(Permission::FILES);
    const int nargs = lua_gettop(L);

    size_t nameLen = 0;
    const char* filename = nullptr;
    if (nargs >= 1 && !lua_isnil(L, 1)) {
        filename = luaL_checklstring(L, 1, &nameLen);
        if (std::strlen(filename) != nameLen) {
            luaL_error(L, "%s: filename contains a zero byte", funcName);
        }
    }
    if (!filename && !hasFiles) {
        raisePermissionError(L, Permission::FILES, noFilenameWhat);
    }
    filenameOut = filename;

    bool outside = false;
    bool missing = false;
    {  // Destroy C++ objects before lua_error / luaL_loadfilex
        if (filename && !hasFiles) {
            PathCheck check = PathCheck::MISSING;
            auto resolved = resolveInsidePluginFolder(plugin->getPath(), Util::fromGFilename(filename), &check, true);
            if (resolved) {
                const std::string resolvedStr = Util::toGFilename(*resolved).c_str();
                lua_pushlstring(L, resolvedStr.data(), resolvedStr.size());
            } else if (check == PathCheck::OUTSIDE) {
                outside = true;
            } else {
                missing = true;
            }
        } else if (filename) {
            lua_pushlstring(L, filename, nameLen);
        } else {
            lua_pushnil(L);
        }
    }
    if (outside) {
        raisePermissionError(L, Permission::FILES, outsideWhat);
    }
    return missing ? ScriptFileResult::MISSING : ScriptFileResult::READY;
}

/// Replaces _G.load when the plugin does not have `everything`: forces text-only mode ("t").
int restrictedLoad(lua_State* L) {
    const int nargs = lua_gettop(L);
    const char* mode = nullptr;
    if (nargs >= 3 && !lua_isnil(L, 3)) {
        mode = luaL_checkstring(L, 3);
    }
    // Strip binary capability: accept text only when 't' is requested or omitted
    const char* effectiveMode = (mode && std::strchr(mode, 't') == nullptr) ? "" : "t";

    const int base = lua_gettop(L);
    lua_pushvalue(L, lua_upvalueindex(1));  // original load
    if (nargs >= 1) {
        lua_pushvalue(L, 1);
    } else {
        lua_pushnil(L);
    }
    if (nargs >= 2) {
        lua_pushvalue(L, 2);
    } else {
        lua_pushnil(L);
    }
    lua_pushstring(L, effectiveMode);
    int callArgs = 3;
    if (nargs >= 4) {
        lua_pushvalue(L, 4);
        callArgs = 4;
    }
    lua_call(L, callArgs, LUA_MULTRET);
    return lua_gettop(L) - base;
}

/// Replaces _G.loadfile when the plugin does not have `everything`.
int restrictedLoadfile(lua_State* L) {
    const int nargs = lua_gettop(L);
    const char* filename = nullptr;
    const auto fileResult = resolveScriptFileArg(L, "loadfile", "loadfile() without a filename",
                                                 "loadfile() outside the plugin's folder", filename);

    const char* mode = nullptr;
    if (nargs >= 2 && !lua_isnil(L, 2)) {
        mode = luaL_checkstring(L, 2);
    }
    const char* effectiveMode = (mode && std::strchr(mode, 't') == nullptr) ? "" : "t";
    const bool hasEnv = nargs >= 3;

    if (fileResult == ScriptFileResult::MISSING) {
        lua_pushnil(L);
        lua_pushfstring(L, "cannot open %s: No such file or directory", filename);
        return 2;
    }

    const char* loadTarget = lua_isnil(L, -1) ? nullptr : lua_tostring(L, -1);
    const int status = luaL_loadfilex(L, loadTarget, effectiveMode);
    if (status == LUA_OK) {
        if (hasEnv) {
            lua_pushvalue(L, 3);
            if (!lua_setupvalue(L, -2, 1)) {
                lua_pop(L, 1);
            }
        }
        return 1;
    }
    lua_pushnil(L);
    lua_insert(L, -2);
    return 2;
}

/// Replaces _G.dofile when the plugin does not have `everything`.
int restrictedDofile(lua_State* L) {
    const char* filename = nullptr;
    if (resolveScriptFileArg(L, "dofile", "dofile() without a filename", "dofile() outside the plugin's folder",
                             filename) == ScriptFileResult::MISSING) {
        return luaL_error(L, "cannot open %s: No such file or directory", filename);
    }

    const char* loadTarget = lua_isnil(L, -1) ? nullptr : lua_tostring(L, -1);
    const int base = lua_gettop(L);
    if (luaL_loadfilex(L, loadTarget, "t") != LUA_OK) {
        return lua_error(L);
    }
    lua_call(L, 0, LUA_MULTRET);
    return lua_gettop(L) - base;
}

/// Replaces package.searchpath when the plugin does not have `files`.
int restrictedSearchpath(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    size_t nameLen = 0;
    const char* name = luaL_checklstring(L, 1, &nameLen);
    size_t pathLen = 0;
    const char* path = luaL_checklstring(L, 2, &pathLen);
    size_t sepLen = 0;
    const char* sep = luaL_optlstring(L, 3, ".", &sepLen);
    size_t repLen = 0;
    const char* rep = luaL_optlstring(L, 4, LUA_DIRSEP, &repLen);

    if (std::strlen(name) != nameLen || std::strlen(path) != pathLen || std::strlen(sep) != sepLen ||
        std::strlen(rep) != repLen) {
        return luaL_error(L, "package.searchpath: argument contains a zero byte");
    }

    bool found = false;
    {
        std::string errReport;
        if (auto resolved = searchLuaPath({name, nameLen}, {path, pathLen}, {sep, sepLen}, {rep, repLen},
                                          plugin->getPath(), !plugin->hasPermission(Permission::FILES), errReport)) {
            const std::string resolvedStr = Util::toGFilename(*resolved).c_str();
            lua_pushlstring(L, resolvedStr.data(), resolvedStr.size());
            found = true;
        } else {
            lua_pushnil(L);
            lua_pushlstring(L, errReport.data(), errReport.size());
        }
    }
    return found ? 1 : 2;
}

/// Replaces package.searchers[2] when the plugin does not have `everything`. Upvalue 1 is the `package` table.
int restrictedLuaSearcher(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    size_t nameLen = 0;
    const char* name = luaL_checklstring(L, 1, &nameLen);
    if (std::strlen(name) != nameLen) {
        return luaL_error(L, "require: module name contains a zero byte");
    }

    lua_getfield(L, lua_upvalueindex(1), "path");
    if (!lua_isstring(L, -1)) {
        return luaL_error(L, "'package.path' must be a string");
    }
    size_t pathLen = 0;
    const char* path = lua_tolstring(L, -1, &pathLen);

    bool found = false;
    {
        std::string errReport;
        if (auto resolved = searchLuaPath({name, nameLen}, {path, pathLen}, ".", LUA_DIRSEP, plugin->getPath(),
                                          !plugin->hasPermission(Permission::FILES), errReport)) {
            const std::string resolvedStr = Util::toGFilename(*resolved).c_str();
            lua_pushlstring(L, resolvedStr.data(), resolvedStr.size());
            found = true;
        } else {
            lua_pushlstring(L, errReport.data(), errReport.size());
        }
    }
    if (!found) {
        return 1;
    }

    const char* resolvedPath = lua_tostring(L, -1);
    if (luaL_loadfilex(L, resolvedPath, "t") != LUA_OK) {
        return luaL_error(L, "error loading module '%s' from file '%s':\n\t%s", name, resolvedPath,
                          lua_tostring(L, -1));
    }
    // Stack: ..., resolvedPath, loadedChunk -> return (loadedChunk, resolvedPath)
    lua_pushvalue(L, -2);
    return 2;
}

struct CallFrame {
    const Control* control;
    const Plugin* plugin;
    bool userAsked;
    bool mayEdit;
    bool mayRunUserAction;
    bool placeTaken = false;  ///< Only read on the first frame of a chain, see takeBackPlace()
};

thread_local std::vector<CallFrame> callStack;

const CallFrame* topFrameFor(const Control* control) {
    for (auto it = callStack.rbegin(); it != callStack.rend(); ++it) {
        if (it->control == control) {
            return &*it;
        }
    }
    return nullptr;
}

}  // namespace

const std::array<PermissionInfo, 4>& permissionTable() { return PERMISSION_TABLE; }

PermissionSet PermissionSet::unlisted() {
    PermissionSet set;
    set.mask = Permission::EVERYTHING;
    set.unlistedFlag = true;
    return set;
}

PermissionSet PermissionSet::empty() { return PermissionSet{}; }

PermissionSet PermissionSet::fromMask(Permission m) {
    PermissionSet set;
    set.mask = hasAny(m, Permission::EVERYTHING) ? Permission::EVERYTHING : m;
    return set;
}

PermissionSet PermissionSet::parse(const char* raw, const char* rawPrograms, const char* rawEnvironment) {
    PermissionSet set;
    auto entries = [](const char* text) {
        std::vector<std::string> result;
        for (const std::string& token: StringUtils::split(text ? text : "", ',')) {
            const std::string entry = StringUtils::trim(token);
            if (!entry.empty() && std::find(result.begin(), result.end(), entry) == result.end()) {
                result.push_back(entry);
            }
        }
        return result;
    };
    if (rawPrograms) {
        set.programs.emplace();
        for (const std::string& name: entries(rawPrograms)) {
            set.tooLongName = set.tooLongName || name.size() > MAX_PROGRAM_NAME;
            (isProgramName(name) ? *set.programs : set.badPrograms).push_back(name);
        }
        set.tooManyPrograms = set.programs->size() > MAX_PROGRAMS;
    }
    set.environment = entries(rawEnvironment);
    if (raw == nullptr) {
        set.mask = Permission::EVERYTHING;
        set.unlistedFlag = true;
        return set;
    }
    for (const std::string& trimmed: entries(raw)) {
        bool matched = false;
        for (const auto& info: PERMISSION_TABLE) {
            if (trimmed == info.name) {
                set.mask |= info.permission;
                matched = true;
                break;
            }
        }
        if (!matched) {
            set.unknown.push_back(trimmed);
        }
    }
    if (hasAny(set.mask, Permission::EVERYTHING)) {
        set.mask = Permission::EVERYTHING;
    }
    return set;
}

std::string PermissionSet::programsProblem() const {
    if (tooManyPrograms) {
        return FS(_F("programs= in plugin.ini names more than {1} programs.") % MAX_PROGRAMS);
    }
    if (tooLongName) {
        return FS(_F("A name under programs= in plugin.ini has more than {1} characters.") % MAX_PROGRAM_NAME);
    }
    return "";
}

PermissionSet PermissionSet::fromStored(const std::string& stored, const std::optional<std::string>& programs) {
    return parse(stored.c_str(), programs ? programs->c_str() : nullptr);
}

std::optional<std::string> PermissionSet::serializePrograms() const {
    if (!limitsPrograms() || !hasAny(mask, Permission::PROCESSES)) {
        return std::nullopt;
    }
    return joined(*programs);
}

bool PermissionSet::has(Permission required) const {
    if (required == Permission::NONE) {
        return true;
    }
    if (isEverything()) {
        return true;
    }
    return (mask & required) == required;
}

bool PermissionSet::isSubsetOf(const PermissionSet& allowed) const {
    if (allowed.isEverything()) {
        return true;
    }
    if (isEverything() || (mask & allowed.mask) != mask) {
        return false;
    }
    if (!hasAny(mask, Permission::PROCESSES) || !allowed.limitsPrograms()) {
        return true;
    }
    return limitsPrograms() && std::all_of(programs->begin(), programs->end(), [&](const std::string& name) {
               return std::find(allowed.programs->begin(), allowed.programs->end(), name) != allowed.programs->end();
           });
}

PermissionSet PermissionSet::addedOver(const PermissionSet& allowed) const {
    if (isSubsetOf(allowed)) {
        return empty();
    }
    if (isEverything()) {
        PermissionSet result;
        result.mask = Permission::EVERYTHING;
        result.unlistedFlag = unlistedFlag;
        return result;
    }
    PermissionSet result;
    for (const auto& info: PERMISSION_TABLE) {
        if (info.permission != Permission::EVERYTHING && has(info.permission) && !allowed.has(info.permission)) {
            result.mask |= info.permission;
        }
    }
    // More programs than before
    if (hasAny(mask, Permission::PROCESSES) && allowed.limitsPrograms()) {
        result.mask |= PermissionSet::fromMask(Permission::PROCESSES).mask;
        result.nowAnyProgram = !limitsPrograms();
        if (limitsPrograms()) {
            result.programs.emplace();
            for (const std::string& name: *programs) {
                if (std::find(allowed.programs->begin(), allowed.programs->end(), name) == allowed.programs->end()) {
                    result.programs->push_back(name);
                }
            }
            if (result.programs->empty()) {
                result.mask = static_cast<Permission>(static_cast<uint8_t>(result.mask) &
                                                      ~static_cast<uint8_t>(Permission::PROCESSES));
                result.programs.reset();
            }
        }
    } else if (hasAny(result.mask, Permission::PROCESSES)) {
        result.programs = programs;
    }
    return result;
}

std::string PermissionSet::serialize() const {
    if (isEverything()) {
        return "everything";
    }
    std::string out;
    for (const auto& info: PERMISSION_TABLE) {
        if (info.permission != Permission::EVERYTHING && hasAny(mask, info.permission)) {
            if (!out.empty()) {
                out += ',';
            }
            out += info.name;
        }
    }
    return out;
}

std::string PermissionSet::describeShort() const {
    if (isUnlisted()) {
        return _("Everything (not listed)");
    }
    if (isEverything()) {
        return _("Everything");
    }
    std::string out;
    for (const auto& info: PERMISSION_TABLE) {
        if (info.permission != Permission::EVERYTHING && hasAny(mask, info.permission)) {
            if (!out.empty()) {
                out += ", ";
            }
            out += fetch_translation(info.shortLabel);
        }
    }
    if (out.empty()) {
        return _("No extra permissions");
    }
    return out;
}

std::string PermissionSet::questionLine(const PermissionInfo& info) const {
    if (info.permission != Permission::PROCESSES) {
        return fetch_translation(info.questionLine);
    }
    if (!limitsPrograms()) {
        return _("Run any program");
    }
    if (programs->empty()) {
        return _("Run other programs: none is named");
    }
    return std::string(_("Run other programs:")) + "\n" + joined(*programs, "\n");
}

std::string PermissionSet::questionNote(const PermissionInfo& info) const {
    if (info.permission != Permission::PROCESSES || (limitsPrograms() && programs->empty())) {
        return "";
    }
    return _("A program can do everything you can do.");
}

std::string PermissionSet::describeAdded() const {
    if (isEverything()) {
        return describeShort();
    }
    std::string out;
    for (const auto& info: PERMISSION_TABLE) {
        if (!hasAny(mask, info.permission)) {
            continue;
        }
        const bool any = info.permission == Permission::PROCESSES && nowAnyProgram;
        out += (out.empty() ? "" : ", ") + std::string(any ? _("any program") : fetch_translation(info.shortLabel));
    }
    if (limitsPrograms() && !programs->empty()) {
        out += ": " + joined(*programs);
    }
    return out;
}

std::vector<std::string> PermissionSet::describeLines() const {
    std::vector<std::string> lines;
    if (isEverything()) {
        lines.emplace_back(isUnlisted() ?
                                   _("This plugin does not say what it needs. It can do everything you can do.") :
                                   _("This plugin asks for everything. It can do everything you can do."));
        // programs= limits nothing here. It still tells who reads it what to expect
        if (programs && !programs->empty()) {
            lines.emplace_back(std::string(_("It names these programs:")) + "\n" + joined(*programs, "\n"));
        }
        return lines;
    }
    for (const auto& info: PERMISSION_TABLE) {
        if (info.permission != Permission::EVERYTHING && hasAny(mask, info.permission)) {
            lines.emplace_back(questionLine(info));
        }
    }
    if (limitsPrograms() && hasAny(mask, Permission::PROCESSES) && !environment.empty()) {
        lines.emplace_back(std::string(_("Sets for these programs:")) + "\n" + joined(environment, "\n"));
    }
    return lines;
}

std::string PermissionSet::describeDetails() const {
    const auto lines = describeLines();
    if (lines.empty()) {
        return _("None");
    }
    std::string out;
    for (const auto& line: lines) {
        if (!out.empty()) {
            out += '\n';
        }
        out += line;
    }
    return out;
}

std::string PermissionSet::describeUnknownWarning() const {
    std::vector<std::string> warnings;
    if (!unknown.empty()) {
        warnings.push_back(FS(_F("Unknown permissions in plugin.ini (ignored): {1}") % joined(unknown)));
    }
    if (!badPrograms.empty()) {
        warnings.push_back(
                FS(_F("Not program names under programs= in plugin.ini (ignored): {1}") % joined(badPrograms)));
    }
    if (programs && !has(Permission::PROCESSES)) {
        warnings.emplace_back(_("programs= in plugin.ini does nothing without permissions=processes."));
    }
    std::string out;
    for (const auto& warning: warnings) {
        out += (out.empty() ? "" : "\n") + warning;
    }
    return out;
}

bool PermissionSet::sameGrant(const PermissionSet& other) const { return isSubsetOf(other) && other.isSubsetOf(*this); }

std::optional<fs::path> resolveInsidePluginFolder(const fs::path& pluginRoot, const fs::path& given, PathCheck* status,
                                                  bool allowAbsoluteInside) {
    auto finish = [status](PathCheck s) -> std::optional<fs::path> {
        if (status) {
            *status = s;
        }
        return std::nullopt;
    };

    if (given.empty()) {
        return finish(PathCheck::MISSING);
    }

    std::error_code ec;
    const fs::path canonicalRoot = fs::canonical(pluginRoot, ec);
    if (ec) {
        return finish(PathCheck::OUTSIDE);
    }

    const bool absolute = Util::isAbsolute(given) || given.has_root_name() || given.has_root_directory();
    if (absolute && !allowAbsoluteInside) {
        return finish(PathCheck::OUTSIDE);
    }

    const fs::path candidate = absolute ? given : (canonicalRoot / given);

    const fs::path canonicalTarget = fs::canonical(candidate, ec);
    if (!ec) {
        if (!isStrictlyInside(canonicalRoot, canonicalTarget)) {
            return finish(PathCheck::OUTSIDE);
        }
        std::error_code regEc;
        if (!fs::is_regular_file(canonicalTarget, regEc) || regEc) {
            return finish(PathCheck::MISSING);
        }
        if (status) {
            *status = PathCheck::INSIDE;
        }
        return canonicalTarget;
    }

    // Target does not exist or is a broken symlink: decide whether it points outside the plugin folder
    std::error_code weakEc;
    const fs::path weakTarget = fs::weakly_canonical(candidate, weakEc);
    if (weakEc || !isStrictlyInside(canonicalRoot, weakTarget)) {
        return finish(PathCheck::OUTSIDE);
    }
    std::error_code symEc;
    const fs::file_status symStatus = fs::symlink_status(candidate, symEc);
    if (!symEc && fs::is_symlink(symStatus)) {
        std::error_code readEc;
        const fs::path linkTarget = fs::read_symlink(candidate, readEc);
        if (!readEc) {
            const fs::path resolvedLink =
                    (Util::isAbsolute(linkTarget) || linkTarget.has_root_name() || linkTarget.has_root_directory()) ?
                            linkTarget :
                            (candidate.parent_path() / linkTarget);
            const fs::path weakLink = fs::weakly_canonical(resolvedLink, weakEc);
            if (weakEc || !isStrictlyInside(canonicalRoot, weakLink)) {
                return finish(PathCheck::OUTSIDE);
            }
        }
    }
    return finish(PathCheck::MISSING);
}

void openRestrictedLibraries(lua_State* L, const Plugin& plugin) {
    const PermissionSet& perms = plugin.getPermissions();

    // 1. Open only the standard libraries allowed by the single STDLIB_RULES table
    for (const auto& lib: STDLIB_RULES) {
        if (perms.has(lib.required)) {
            luaL_requiref(L, lib.name, lib.open, 1);
            lua_pop(L, 1);
        }
    }

    // 2. Remove forbidden functions from the opened libraries using the single STDLIB_MEMBER_RULES table
    for (const auto& rule: STDLIB_MEMBER_RULES) {
        // os.execute and io.popen take any command: not there for who may only start some programs
        if (!perms.has(rule.required) || (rule.required == Permission::PROCESSES && perms.limitsPrograms())) {
            lua_getglobal(L, rule.table);
            if (lua_istable(L, -1)) {
                lua_pushnil(L);
                lua_setfield(L, -2, rule.member);
            }
            lua_pop(L, 1);
        }
    }

    // 3. Configure package.path, package.cpath, package.preload, package.searchpath and package.searchers
    lua_getglobal(L, "package");
    if (lua_istable(L, -1)) {
        const fs::path pluginLua = plugin.getPath() / "?.lua";
        const fs::path pluginInit = plugin.getPath() / "?" / "init.lua";
        const std::string ownPath =
                std::string(Util::toGFilename(pluginLua).c_str()) + ";" + Util::toGFilename(pluginInit).c_str();

        if (perms.has(Permission::FILES)) {
            // Preserve existing behavior: prepend plugin folder to Lua's default package.path
            lua_getfield(L, -1, "path");
            const char* existing = lua_tostring(L, -1);
            const std::string combined =
                    std::string(Util::toGFilename(pluginLua).c_str()) + ";" + (existing ? existing : "");
            lua_pop(L, 1);
            lua_pushlstring(L, combined.data(), combined.size());
            lua_setfield(L, -2, "path");
        } else {
            // Confine package.path to the plugin's own folder
            lua_pushlstring(L, ownPath.data(), ownPath.size());
            lua_setfield(L, -2, "path");

            lua_pushcfunction(L, guardedStdlib<restrictedSearchpath>);
            lua_setfield(L, -2, "searchpath");
        }

        if (!perms.has(Permission::EVERYTHING)) {
            // Never allow C modules without `everything`
            lua_pushliteral(L, "");
            lua_setfield(L, -2, "cpath");

            // Clear any entries in package.preload (same table as LUA_REGISTRYINDEX["_PRELOAD"])
            lua_getfield(L, -1, "preload");
            if (lua_istable(L, -1)) {
                lua_pushnil(L);
                while (lua_next(L, -2) != 0) {
                    lua_pop(L, 1);  // pop value, keep key
                    lua_pushvalue(L, -1);
                    lua_pushnil(L);
                    lua_rawset(L, -4);
                }
            }
            lua_pop(L, 1);  // preload

            // Keep only preload [1] and our restricted Lua searcher [2]; remove C searchers [3], [4]
            lua_getfield(L, -1, "searchers");
            if (lua_istable(L, -1)) {
                lua_pushvalue(L, -2);  // upvalue 1: package table
                lua_pushcclosure(L, guardedStdlib<restrictedLuaSearcher>, 1);
                lua_rawseti(L, -2, 2);

                const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, -1));
                for (lua_Integer i = 3; i <= count; ++i) {
                    lua_pushnil(L);
                    lua_rawseti(L, -2, i);
                }
            }
            lua_pop(L, 1);  // searchers
        }
    }
    lua_pop(L, 1);  // package

    // 4. Without `everything`, restrict load/loadfile/dofile to text chunks (and own folder without `files`)
    if (!perms.has(Permission::EVERYTHING)) {
        lua_pushglobaltable(L);

        lua_getfield(L, -1, "load");
        if (lua_isfunction(L, -1)) {
            lua_pushcclosure(L, guardedStdlib<restrictedLoad>, 1);
            lua_setfield(L, -2, "load");
        } else {
            lua_pop(L, 1);
        }

        lua_pushcfunction(L, guardedStdlib<restrictedLoadfile>);
        lua_setfield(L, -2, "loadfile");

        lua_pushcfunction(L, guardedStdlib<restrictedDofile>);
        lua_setfield(L, -2, "dofile");

        lua_pop(L, 1);  // _G
    }
}

void raisePermissionError(lua_State* L, Permission missing, const char* what) {
    const char* name = permissionName(missing);
    if (missing == Permission::EDIT) {
        luaL_error(L,
                   "%s cannot change the document from a callback without the \"%s\" permission (add permissions=%s "
                   "under [plugin] in plugin.ini)",
                   what, name, name);
    }
    luaL_error(L, "%s requires the \"%s\" permission (add permissions=%s under [plugin] in plugin.ini)", what, name,
               name);
    std::abort();
}

void requirePermission(lua_State* L, Permission required, const char* what) {
    if (required == Permission::NONE) {
        return;
    }
    const Plugin* plugin = Plugin::getPluginFromLua(L);
    if (hasAny(required, Permission::EVERYTHING) && !plugin->hasPermission(Permission::EVERYTHING)) {
        raisePermissionError(L, Permission::EVERYTHING, what);
    }
    if (hasAny(required, Permission::FILES) && !plugin->hasPermission(Permission::FILES)) {
        raisePermissionError(L, Permission::FILES, what);
    }
    if (hasAny(required, Permission::PROCESSES) && !plugin->hasPermission(Permission::PROCESSES)) {
        raisePermissionError(L, Permission::PROCESSES, what);
    }
    if (hasAny(required, Permission::EDIT) && !PluginCallScope::canEditDocument(plugin->getControl(), *plugin)) {
        raisePermissionError(L, Permission::EDIT, what);
    }
}

void requireActionPermission(lua_State* L, const Control* control, Action action, const char* what) {
    const Plugin* plugin = Plugin::getPluginFromLua(L);
    if (ActionDatabase::requiresUserAction(action) && !PluginCallScope::canRunUserAction(control, *plugin)) {
        raisePermissionError(L, Permission::EVERYTHING, what);
    }
    if (ActionDatabase::editsDocument(action, control)) {
        requirePermission(L, Permission::EDIT, what);
    }
}

PluginCallScope::PluginCallScope(const Control* control, const Plugin& plugin, bool userAsked): control(control) {
    if (!control) {
        return;
    }
    const CallFrame* parent = topFrameFor(control);
    const bool effectiveUserAsked = userAsked && (!parent || parent->userAsked);
    const bool effectiveMayEdit =
            (!parent || parent->mayEdit) && (effectiveUserAsked || plugin.hasPermission(Permission::EDIT));
    const bool effectiveMayRunUserAction = (!parent || parent->mayRunUserAction) &&
                                           (effectiveUserAsked || plugin.hasPermission(Permission::EVERYTHING));
    callStack.push_back({control, &plugin, effectiveUserAsked, effectiveMayEdit, effectiveMayRunUserAction});
    active = true;
}

PluginCallScope::~PluginCallScope() {
    if (active) {
        callStack.pop_back();
    }
}

bool PluginCallScope::isUserCallActive(const Control* control) {
    const CallFrame* frame = topFrameFor(control);
    return frame && frame->userAsked;
}

bool PluginCallScope::takeBackPlace(const Control* control) {
    const auto first = std::find_if(callStack.begin(), callStack.end(),
                                    [control](const CallFrame& f) { return f.control == control; });
    if (first == callStack.end() || !first->userAsked || first->placeTaken) {
        return false;
    }
    first->placeTaken = true;
    return true;
}

bool PluginCallScope::canEditDocument(const Control* control, const Plugin& plugin) {
    if (const CallFrame* frame = topFrameFor(control)) {
        return frame->mayEdit;
    }
    return plugin.hasPermission(Permission::EDIT);
}

bool PluginCallScope::canRunUserAction(const Control* control, const Plugin& plugin) {
    if (const CallFrame* frame = topFrameFor(control)) {
        return frame->mayRunUserAction;
    }
    return plugin.hasPermission(Permission::EVERYTHING);
}

}  // namespace xoj::plugin

#endif
