/*
 * Xournal++
 *
 * The files of a job of a plugin's script: its private folder, and what the script gets for each file
 *
 * A file is looked at when something is done with it: see PrivateFolder for what is refused. All slow work is done by
 * one thread, in order, while the job waits. Small texts which the script writes are collected first, so that writing
 * also works where the script cannot wait. Before anything else is done all of them are on the disk.
 *
 * The folder goes away with this object, beside the main thread. If the program is killed, removeLeftovers() at its
 * next start does it.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstddef>     // for size_t
#include <cstdint>     // for uint64_t
#include <functional>  // for function
#include <limits>      // for numeric_limits
#include <map>         // for map
#include <memory>      // for shared_ptr, unique_ptr
#include <string>      // for string
#include <vector>      // for vector

#include "filesystem.h"  // for path

extern "C" {
#include <lua.h>  // for lua_State
}

namespace xoj::plugin {

/// Whoever starts the job owns it, and lets go of it when the job is over. What the script has kept is useless then
class ScriptFiles final: public std::enable_shared_from_this<ScriptFiles> {
public:
    struct Limits {
        size_t buffer = size_t{1} << 20;      ///< Of texts which are not written yet
        size_t readAtOnce = size_t{1} << 28;  ///< In one call
        /// For tests: the disk is full when so much was written
        std::uint64_t disk = std::numeric_limits<std::uint64_t>::max();
    };

    /// Makes the metatable of a file. Once for each state, before the script runs
    static void open(lua_State* L);
    /// Where the folders of all jobs are. It need not exist
    static fs::path parentFolder();

    /// @return nullptr, with a sentence for the user in `error`, if there can be no folder
    static std::shared_ptr<ScriptFiles> create(const fs::path& parent, Limits limits, std::string& error);
    ~ScriptFiles();
    ScriptFiles(const ScriptFiles&) = delete;
    ScriptFiles& operator=(const ScriptFiles&) = delete;

    /// For programs of the job
    const fs::path& getFolder() const;

    // For functions which ScriptJob::call() calls. They return the number of results, or wait

    /// job:file(name), with the name at `index`. It need not exist
    int pushFile(lua_State* L, int index);
    /// job:files(pattern), with the pattern or nil at `index`, which is the last value on the stack
    int pushFiles(lua_State* L, int index);
    /// job.source: a file anywhere, which can only be read
    void pushSource(lua_State* L, fs::path path, std::string name);
    /// Goes on with `then` when all texts are on the disk. `name` is the function of the script, for the error
    int flush(lua_State* L, const char* name, std::function<int(lua_State*)> then);

private:
    struct Shared;
    struct File;
    struct Position;
    struct Found;
    class Worker;
    /// What a text, a picture or a file for file:write() holds
    struct Bytes {
        const char* data;
        size_t size;
        std::shared_ptr<const std::string> holder;  ///< Empty for a text of Lua, which stays on the stack
    };
    /// Runs in the thread. Returns why the job has to end, or nothing
    using Work = std::function<std::string(Shared&)>;
    using Then = std::function<int(lua_State*)>;

    ScriptFiles(std::shared_ptr<Shared> shared, Limits limits);

    /// First writes what waits, then does `work`, and goes on with `then`
    /// @param canBlock where the script cannot wait, the program stands still instead
    int perform(lua_State* L, const char* name, bool canBlock, Work work, Then then);

    static File& toFile(lua_State* L);
    static std::shared_ptr<ScriptFiles> filesOf(const File& file);
    static int index(lua_State* L);
    static int read(lua_State* L);
    static int write(lua_State* L);
    void push(lua_State* L, std::string name, fs::path chosen = {});
    int readAll(lua_State* L, const File& file);
    int readPiece(lua_State* L, const File& file, size_t count);
    int size(lua_State* L, const File& file);
    int writeBytes(lua_State* L, const std::string& name, Bytes bytes, size_t from);
    int writeFile(lua_State* L, const std::string& name, const File& from);
    int pushFound(lua_State* L, int index, const std::shared_ptr<std::vector<std::string>>& names, size_t from);
    /// The script writes to this file. @throw ScriptError if it is the same as another one on Windows
    void claim(const std::string& name);
    /// Only a few files keep what was read ahead
    void keepAhead(const std::shared_ptr<Position>& position);

    std::shared_ptr<Shared> shared;  ///< With the thread. Whoever lets go last deletes the folder
    std::unique_ptr<Worker> worker;
    const Limits limits;

    std::map<std::string, std::string> waiting;  ///< Texts which are not written yet, by file
    size_t waitingBytes = 0;
    std::map<std::string, std::string> spellings;  ///< Of files and folders which the script made, by the name in small
    std::map<std::string, size_t> writes;          ///< How often the script has written to a file
    std::vector<std::weak_ptr<Position>> ahead;    ///< The last one was used last
};

}  // namespace xoj::plugin

#endif
