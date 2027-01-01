#include "ScriptFiles.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>           // for min, max, clamp
#include <atomic>              // for atomic
#include <condition_variable>  // for condition_variable
#include <cstring>             // for strcmp
#include <deque>               // for deque
#include <exception>           // for exception
#include <future>              // for promise
#include <mutex>               // for mutex, unique_lock
#include <new>                 // for placement new
#include <optional>            // for optional
#include <string_view>         // for string_view
#include <system_error>        // for error_code
#include <utility>             // for move, exchange

#include <glib.h>  // for g_utf8_casefold

#include "api/Tables.h"                // for toImage
#include "util/LeavableThread.h"       // for LeavableThread
#include "util/PathUtil.h"             // for toUri, toGFilename, toDisplayName
#include "util/PlaceholderString.h"    // for PlaceholderString
#include "util/PrivateFolder.h"        // for PrivateFolder, OpenFile, isNameOnWindows
#include "util/Util.h"                 // for execInUiThread
#include "util/i18n.h"                 // for _, _F, FS
#include "util/raii/CStringWrapper.h"  // for OwnedCString

#include "ScriptError.h"  // for ScriptError, errorMessage
#include "ScriptJob.h"    // for ScriptJob

extern "C" {
#include <lauxlib.h>
}

using xoj::util::OpenFile;
using xoj::util::PrivateFolder;

namespace xoj::plugin {

namespace {
constexpr const char* METATABLE = "xoj.File";
constexpr const char* FIND_KEY = "Xournalpp_FindInName";
/// What the thread reads or copies before it looks whether the job has ended
constexpr size_t CHUNK = size_t{4} << 20;
constexpr size_t SMALL_CHUNK = size_t{1} << 16;
/// So much is read ahead for a script which takes small pieces
constexpr size_t AHEAD = size_t{1} << 20;
/// What a file costs which waits to be written, beside its name and text
constexpr size_t FILE_COST = 64;
/// So many files are given to Lua before the window gets its turn
constexpr size_t FILES_AT_ONCE = 200;
constexpr size_t MAX_NAME = 200;

/// A text as it can be shown: the name of a file need not be valid, nor a message of Windows
std::string shown(const std::string& name) {
    return util::OwnedCString::assumeOwnership(g_utf8_make_valid(name.data(), static_cast<gssize>(name.size()))).get();
}

/// What the user reads if a file cannot be written
std::string writeProblem(const std::string& name, const std::error_code& error) {
    if (error == std::errc::no_space_on_device) {
        return _("There is no space left on the disk for the files of the plugin.");
    }
    return FS(_F("\"{1}\" cannot be written in the folder of the plugin: {2}") % shown(name) % shown(error.message()));
}

std::string readProblem(const std::string& name, const std::error_code& error) {
    return FS(_F("\"{1}\" cannot be read: {2}") % shown(name) % shown(error.message()));
}

std::string changedProblem(const std::string& name) {
    return FS(_F("\"{1}\" was changed while it was read.") % shown(name));
}

/// The name in the one way in which it is kept: "./a//b" is "a/b"
std::string checkedName(std::string_view given) {
    const auto quoted = [&]() { return "\"" + shown(std::string(given)) + "\""; };
    const bool hasDrive = given.size() >= 3 && given[1] == ':' && (given[2] == '/' || given[2] == '\\');
    bool outside = given.starts_with('/') || given.starts_with('\\') || hasDrive;
    bool usable = given.size() <= MAX_NAME && g_utf8_validate(given.data(), static_cast<gssize>(given.size()), nullptr);
    std::string name;
    for (size_t from = 0; from < given.size();) {
        const size_t end = std::min(given.find_first_of("/\\", from), given.size());
        const std::string_view part = given.substr(from, end - from);
        outside = outside || part == "..";
        usable = usable && (end == given.size() || given[end] == '/');
        if (!part.empty() && part != ".") {
            usable = usable && util::isNameOnWindows(part);
            (name += name.empty() ? "" : "/") += part;
        }
        from = end + 1;
    }
    if (outside) {
        throw ScriptError(quoted() + " is outside of the folder of the job");
    }
    if (given.size() > MAX_NAME) {
        throw ScriptError("file: a name has at most 200 bytes");
    }
    if (!usable) {
        throw ScriptError("file: " + quoted() + " is no name on Windows");
    }
    if (name.empty() || given.ends_with('/')) {
        throw ScriptError("file: " + quoted() + " is no name of a file");
    }
    return name;
}

/// Calls `function` for this function of the script, as the library does it
int guarded(lua_State* L) { return ScriptJob::call(L, lua_tocfunction(L, lua_upvalueindex(1))); }

/// Whether the pattern at `pattern` is in the name. Without a pattern it always is
bool fits(lua_State* L, int pattern, const std::string& name) {
    if (lua_isnil(L, pattern)) {
        return true;
    }
    lua_getfield(L, LUA_REGISTRYINDEX, FIND_KEY);
    lua_pushlstring(L, name.data(), name.size());
    lua_pushvalue(L, pattern);
    // Protected: an error of Lua would skip destructors
    const bool ok = lua_pcall(L, 2, 1, 0) == LUA_OK;
    const std::string error = ok ? "" : errorMessage(L);
    const bool result = ok && !lua_isnil(L, -1);
    lua_pop(L, 1);
    if (!ok) {
        throw ScriptError("files: " + error);
    }
    return result;
}

int pushProblem(lua_State* L, const std::string& problem) {
    lua_pushnil(L);
    lua_pushlstring(L, problem.data(), problem.size());
    return 2;
}
}  // namespace

/// What the thread works with
struct ScriptFiles::Shared {
    std::unique_ptr<PrivateFolder> folder;
    std::atomic<bool> stop = false;  ///< The job has ended
    std::uint64_t disk;              ///< What may still be written. Only for the thread

    std::error_code append(const OpenFile& file, const char* data, size_t size) {
        if (size > disk) {
            return std::make_error_code(std::errc::no_space_on_device);
        }
        disk -= size;
        return file.append(data, size);
    }

    /// Reads up to `count` bytes, unless the job ends. A file which is not as in `seen` has changed
    void read(const std::string& name, const fs::path& chosen, std::uint64_t offset, size_t count, Found& found) const;
    std::string copy(const std::string& name, const fs::path& chosen, const std::string& to);
    std::optional<OpenFile> openToRead(const std::string& name, const fs::path& chosen, std::string& problem) const {
        std::error_code error;
        auto file = chosen.empty() ? folder->open(name, error) : OpenFile::openChosen(chosen, error);
        if (!file) {
            problem = error == std::errc::no_such_file_or_directory ?
                              FS(_F("There is no file \"{1}\".") % shown(name)) :
                              readProblem(name, error);
        }
        return file;
    }
};

struct ScriptFiles::Found {
    std::string bytes;
    std::string problem;  ///< Empty if there is none
    bool atEnd = false;
    std::optional<OpenFile::Stamp> seen;  ///< How the file was before, if it was read before
};

/// How far the script has read a file piece by piece
struct ScriptFiles::Position {
    std::uint64_t offset = 0;  ///< Behind what was read ahead
    std::string ahead;
    size_t used = 0;     ///< Of it
    bool atEnd = false;  ///< There was nothing behind it
    std::optional<OpenFile::Stamp> seen;
    size_t writes = 0;  ///< Of the script, when it was read

    size_t available() const { return ahead.size() - used; }
    void forgetAhead() {
        offset -= available();
        std::string().swap(ahead);
        used = 0;
        atEnd = false;
    }
};

/// The value of the script. It must not keep the folder
struct ScriptFiles::File {
    std::weak_ptr<ScriptFiles> files;
    std::string name;
    fs::path chosen;  ///< Of job.source. Empty: it is in the folder
    std::shared_ptr<Position> position = std::make_shared<Position>();
};

/// Does one work after the other in a thread. Only the thread has the folder, so it is the one which deletes it
class ScriptFiles::Worker {
public:
    explicit Worker(std::shared_ptr<Shared> shared) {
        thread.start([queue = queue, shared = std::move(shared)](util::LeavableThread::Owner& owner) mutable {
            (void)owner.workWithout([&]() {
                queue->run(*shared);
                // Here: whoever leaves the thread would wait for it afterwards
                shared.reset();
            });
        });
    }
    /// Does not wait. What was not begun is not done any more
    ~Worker() {
        {
            std::lock_guard lock(queue->mutex);
            queue->closed = true;
        }
        queue->changed.notify_one();
        thread.leave();
    }
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    void add(std::function<void(Shared&)> work) {
        {
            std::lock_guard lock(queue->mutex);
            queue->works.push_back(std::move(work));
        }
        queue->changed.notify_one();
    }

private:
    struct Queue {
        std::mutex mutex;
        std::condition_variable changed;
        std::deque<std::function<void(Shared&)>> works;
        bool closed = false;

        void run(Shared& shared) {
            std::unique_lock lock(mutex);
            while (true) {
                changed.wait(lock, [this]() { return closed || !works.empty(); });
                if (closed) {
                    return;
                }
                auto work = std::move(works.front());
                works.pop_front();
                lock.unlock();
                work(shared);
                work = nullptr;  // What it holds is for the main thread
                lock.lock();
            }
        }
    };
    std::shared_ptr<Queue> queue = std::make_shared<Queue>();
    util::LeavableThread thread;
};

void ScriptFiles::Shared::read(const std::string& name, const fs::path& chosen, std::uint64_t offset, size_t count,
                               Found& found) const {
    const auto file = openToRead(name, chosen, found.problem);
    if (!file) {
        return;
    }
    const auto before = file->stamp();
    if (!before || (found.seen && *found.seen != *before)) {
        found.problem = changedProblem(name);
        return;
    }
    found.seen = before;
    // One more, to see the end. The size is no promise
    const std::uint64_t left = before->size > offset ? before->size - offset : 0;
    found.bytes.reserve(static_cast<size_t>(std::min<std::uint64_t>(count, left + 1)));
    std::error_code error;
    while (found.bytes.size() < count && !stop) {
        const size_t had = found.bytes.size();
        const size_t room = std::clamp(found.bytes.capacity() - had, SMALL_CHUNK, CHUNK);
        const size_t wanted = std::min(count - had, room);
        found.bytes.resize(had + wanted);
        const size_t got = file->read(offset + had, found.bytes.data() + had, wanted, error);
        found.bytes.resize(had + got);
        if (error) {
            found.problem = readProblem(name, error);
            return;
        }
        if (got == 0) {
            found.atEnd = true;
            break;
        }
        if (found.bytes.size() > left && file->stamp() != before) {
            break;  // It has grown. Somebody who goes on writing could keep the thread here
        }
    }
    if (file->stamp() != before) {
        found.problem = changedProblem(name);
    }
}

std::string ScriptFiles::Shared::copy(const std::string& name, const fs::path& chosen, const std::string& to) {
    std::string problem;
    const auto from = openToRead(name, chosen, problem);
    if (!from) {
        return problem;
    }
    const auto before = from->stamp();
    std::error_code error;
    const auto target = folder->openForWriting(to, error);
    if (!target) {
        return writeProblem(to, error);
    }
    if (!before) {
        return changedProblem(name);
    }
    std::string chunk(static_cast<size_t>(std::clamp<std::uint64_t>(before->size, 1, CHUNK)), '\0');
    // Not until its end: a file which is added to itself would have none
    for (std::uint64_t offset = 0; offset < before->size && !stop;) {
        const size_t wanted = static_cast<size_t>(std::min<std::uint64_t>(chunk.size(), before->size - offset));
        const size_t got = from->read(offset, chunk.data(), wanted, error);
        if (error) {
            return readProblem(name, error);
        }
        if (got == 0) {
            return changedProblem(name);
        }
        if (const auto failure = append(*target, chunk.data(), got)) {
            return writeProblem(to, failure);
        }
        offset += got;
    }
    const bool toItself = chosen.empty() && name == to;
    return toItself || from->stamp() == before ? "" : changedProblem(name);
}

ScriptFiles::ScriptFiles(std::shared_ptr<Shared> files, Limits limits):
        shared(*files), worker(std::make_unique<Worker>(std::move(files))), limits(limits) {}

ScriptFiles::~ScriptFiles() { shared.stop = true; }

fs::path ScriptFiles::parentFolder() {
    // Once: XDG_CACHE_HOME may be relative to the folder in which the program was started
    static const fs::path folder = fs::absolute(Util::getCacheSubfolder("")) / "plugin-jobs";
    return folder;
}

std::shared_ptr<ScriptFiles> ScriptFiles::create(const fs::path& parent, Limits limits, std::string& error) {
    std::string reason;
    try {
        std::error_code code;
        auto shared = std::make_shared<Shared>();
        shared->disk = limits.disk;
        shared->folder = PrivateFolder::create(parent, code);
        if (shared->folder) {
            return std::shared_ptr<ScriptFiles>(new ScriptFiles(std::move(shared), limits));
        }
        reason = shown(code.message());
    } catch (const std::exception& e) {
        reason = e.what();  // There can be no thread
    }
    error = FS(_F("There can be no folder for the files of the plugin: {1}") % reason);
    return nullptr;
}

const fs::path& ScriptFiles::getFolder() const { return shared.folder->path(); }

void ScriptFiles::open(lua_State* L) {
    const auto pushGuarded = [L](lua_CFunction function) {
        lua_pushcfunction(L, function);
        lua_pushcclosure(L, guarded, 1);
    };
    luaL_newmetatable(L, METATABLE);
    lua_pushcfunction(L, index);
    lua_newtable(L);
    pushGuarded(read);
    lua_setfield(L, -2, "read");
    pushGuarded(write);
    lua_setfield(L, -2, "write");
    lua_pushcclosure(L, guarded, 2);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, [](lua_State* state) {
        static_cast<File*>(luaL_checkudata(state, 1, METATABLE))->~File();
        return 0;
    });
    lua_setfield(L, -2, "__gc");
    lua_pushstring(L, METATABLE);  // the script cannot take the metatable and call __gc itself
    lua_setfield(L, -2, "__metatable");
    lua_pop(L, 1);
    // The one of Lua, whatever the script does with its table
    lua_getglobal(L, "string");
    lua_getfield(L, -1, "find");
    lua_setfield(L, LUA_REGISTRYINDEX, FIND_KEY);
    lua_pop(L, 1);
}

int ScriptFiles::perform(lua_State* L, const char* name, bool canBlock, Work work, Then then) {
    struct Task {
        std::map<std::string, std::string> texts;
        Work work;
        std::string problem;
    };
    auto task = std::make_shared<Task>();
    const auto begin = [&](std::function<void()> done) {
        task->texts = std::exchange(waiting, {});
        task->work = std::move(work);
        waitingBytes = 0;
        worker->add([task, done = std::move(done)](Shared& shared) {
            try {
                for (const auto& [file, text]: task->texts) {
                    if (shared.stop) {
                        break;
                    }
                    std::error_code error;
                    const auto opened = shared.folder->openForWriting(file, error);
                    if (opened) {
                        error = shared.append(*opened, text.data(), text.size());
                    }
                    if (error) {
                        task->problem = writeProblem(file, error);
                        break;
                    }
                }
                if (task->problem.empty() && task->work && !shared.stop) {
                    task->problem = task->work(shared);
                }
            } catch (const std::exception& e) {
                task->problem = e.what();  // No memory is left
            }
            task->texts.clear();
            done();
        });
    };
    const auto finish = [task, then = std::move(then)](lua_State* state) {
        return task->problem.empty() ? then(state) : ScriptJob::fail(state, task->problem);
    };
    if (!canBlock || ScriptJob::canWait(L)) {
        return ScriptJob::wait(
                L, name,
                [&](ScriptJob::Wake wake) { begin([wake = std::move(wake)]() { Util::execInUiThread(wake); }); },
                finish);
    }
    auto done = std::make_shared<std::promise<void>>();
    begin([done]() { done->set_value(); });
    done->get_future().wait();
    return finish(L);
}

int ScriptFiles::flush(lua_State* L, const char* name, std::function<int(lua_State*)> then) {
    return perform(L, name, false, {}, std::move(then));
}

auto ScriptFiles::toFile(lua_State* L) -> File& { return *static_cast<File*>(luaL_checkudata(L, 1, METATABLE)); }

ScriptFiles& ScriptFiles::filesOf(const File& file) {
    // Not the pointer: an error of Lua skips destructors, and the folder would stay. Whoever owns it lets go of it
    // between two calls of the script only
    auto* files = file.files.lock().get();
    if (!files) {
        throw ScriptError("this job has ended");
    }
    return *files;
}

void ScriptFiles::push(lua_State* L, std::string name, fs::path chosen) {
    new (lua_newuserdata(L, sizeof(File))) File{weak_from_this(), std::move(name), std::move(chosen)};
    luaL_setmetatable(L, METATABLE);
}

int ScriptFiles::pushFile(lua_State* L, int index) {
    size_t length = 0;
    const char* name = luaL_checklstring(L, index, &length);
    push(L, checkedName({name, length}));
    return 1;
}

void ScriptFiles::pushSource(lua_State* L, fs::path path, std::string name) {
    push(L, std::move(name), fs::absolute(path));
}

int ScriptFiles::pushFiles(lua_State* L, int index) {
    if (!lua_isnoneornil(L, index)) {
        luaL_checkstring(L, index);
    }
    lua_settop(L, index);
    fits(L, index, "");  // A wrong pattern is told at once, also if there is no file
    lua_newtable(L);
    auto names = std::make_shared<std::vector<std::string>>();
    return perform(
            L, "job:files", false,
            [names](Shared& files) {
                *names = files.folder->list(files.stop);
                return std::string();
            },
            [self = shared_from_this(), index, names](lua_State* state) {
                return self->pushFound(state, index, names, 0);
            });
}

int ScriptFiles::pushFound(lua_State* L, int index, const std::shared_ptr<std::vector<std::string>>& names,
                           size_t from) {
    const size_t end = std::min(names->size(), from + FILES_AT_ONCE);
    for (size_t i = from; i < end; ++i) {
        if (fits(L, index, (*names)[i])) {
            push(L, std::move((*names)[i]));
            lua_rawseti(L, index + 1, static_cast<lua_Integer>(lua_rawlen(L, index + 1)) + 1);
        }
    }
    if (end == names->size()) {
        lua_settop(L, index + 1);
        return 1;
    }
    return ScriptJob::wait(
            L, "job:files", [](const ScriptJob::Wake& wake) { wake(); },
            [self = shared_from_this(), index, names, end](lua_State* state) {
                return self->pushFound(state, index, names, end);
            });
}

/// file.name and so on. The second upvalue is the table of the methods
int ScriptFiles::index(lua_State* L) {
    const File& file = toFile(L);
    const char* field = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : luaL_typename(L, 2);
    lua_pushvalue(L, 2);
    if (lua_rawget(L, lua_upvalueindex(2)) != LUA_TNIL) {
        return 1;
    }
    ScriptFiles& files = filesOf(file);
    if (std::strcmp(field, "size") == 0) {
        return files.size(L, file);
    }
    std::string text;
    const fs::path path = file.chosen.empty() ? files.shared.folder->pathOf(file.name) : file.chosen;
    if (std::strcmp(field, "name") == 0) {
        text = file.name;
    } else if (std::strcmp(field, "path") == 0) {
        text = Util::toGFilename(path).c_str();
    } else if (std::strcmp(field, "uri") == 0) {
        text = Util::toUri(path).value_or("");
    } else {
        throw ScriptError("a file has no \"" + shown(field) + "\"");
    }
    lua_pushlstring(L, text.data(), text.size());
    return 1;
}

int ScriptFiles::size(lua_State* L, const File& file) {
    auto size = std::make_shared<std::optional<std::uint64_t>>();
    return perform(
            L, "file.size", false,
            [size, name = file.name, chosen = file.chosen](Shared& files) {
                std::string problem;
                const auto opened = files.openToRead(name, chosen, problem);
                if (const auto stamp = opened ? opened->stamp() : std::nullopt) {
                    *size = stamp->size;
                }
                return std::string();
            },
            [size](lua_State* state) {
                if (*size) {
                    lua_pushinteger(state, static_cast<lua_Integer>(**size));
                } else {
                    lua_pushnil(state);
                }
                return 1;
            });
}

int ScriptFiles::read(lua_State* L) {
    const File& file = toFile(L);
    if (lua_gettop(L) > 2) {
        throw ScriptError("file:read takes one number, or nothing");
    }
    const bool all = lua_isnoneornil(L, 2);
    const lua_Integer count = all ? 0 : luaL_checkinteger(L, 2);
    ScriptFiles& files = filesOf(file);
    if (all) {
        return files.readAll(L, file);
    }
    if (count < 1 || static_cast<std::uint64_t>(count) > files.limits.readAtOnce) {
        throw ScriptError("file:read: the number of bytes is from 1 to " + std::to_string(files.limits.readAtOnce));
    }
    return files.readPiece(L, file, static_cast<size_t>(count));
}

int ScriptFiles::readAll(lua_State* L, const File& file) {
    auto found = std::make_shared<Found>();
    return perform(
            L, "file:read", false,
            [found, name = file.name, chosen = file.chosen, most = limits.readAtOnce](Shared& files) {
                files.read(name, chosen, 0, most + 1, *found);
                if (found->bytes.size() <= most) {
                    return std::string();
                }
                return FS(_F("\"{1}\" is too large for the plugin: it can read {2} MiB at once.") % shown(name) %
                          (most >> 20));
            },
            [found](lua_State* state) {
                if (!found->problem.empty()) {
                    return pushProblem(state, found->problem);
                }
                lua_pushlstring(state, found->bytes.data(), found->bytes.size());
                return 1;
            });
}

int ScriptFiles::pushPiece(lua_State* L, Position& position, size_t count) {
    const size_t size = std::min(count, position.available());
    if (size == 0) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushlstring(L, position.ahead.data() + position.used, size);
    position.used += size;
    return 1;
}

int ScriptFiles::readPiece(lua_State* L, const File& file, size_t count) {
    Position& position = *file.position;
    if (const size_t now = writes[file.name]; file.chosen.empty() && position.writes != now) {
        // The script itself has added something
        position.writes = now;
        position.seen.reset();
        position.atEnd = false;
    }
    if (position.available() >= count || (position.atEnd && position.available() > 0)) {
        return pushPiece(L, position, count);
    }
    // Only the file which was read last keeps what was read ahead
    if (const auto last = ahead.lock(); last && last != file.position) {
        last->forgetAhead();
    }
    ahead = file.position;
    auto found = std::make_shared<Found>();
    found->seen = position.seen;
    const size_t missing = std::max(count, std::min(AHEAD, limits.readAtOnce)) - position.available();
    return perform(
            L, "file:read", false,
            [found, name = file.name, chosen = file.chosen, offset = position.offset, missing](Shared& files) {
                files.read(name, chosen, offset, missing, *found);
                return std::string();
            },
            [found, position = file.position, count](lua_State* state) {
                if (!found->problem.empty()) {
                    *position = Position{.writes = position->writes};  // The next one begins at the front
                    return pushProblem(state, found->problem);
                }
                position->ahead.erase(0, std::exchange(position->used, 0));
                position->ahead += found->bytes;
                position->offset += found->bytes.size();
                position->atEnd = found->atEnd;
                position->seen = found->seen;
                std::string().swap(found->bytes);
                return pushPiece(state, *position, count);
            });
}

int ScriptFiles::write(lua_State* L) {
    const File& file = toFile(L);
    if (lua_gettop(L) > 2) {
        throw ScriptError("file:write takes one value");
    }
    lua_settop(L, 2);
    ScriptFiles& files = filesOf(file);
    if (!file.chosen.empty()) {
        throw ScriptError("file:write: the source cannot be changed");
    }
    if (const auto* from = static_cast<const File*>(luaL_testudata(L, 2, METATABLE))) {
        if (&filesOf(*from) != &files) {
            throw ScriptError("file:write: the file is one of another job");
        }
        files.claim(file.name);
        return files.writeFile(L, file.name, *from);
    }
    Bytes bytes{};
    if (const auto* image = api::toImage(L, 2)) {
        bytes = {image->bytes->data(), image->bytes->size(), image->bytes};
    } else if (lua_type(L, 2) == LUA_TSTRING) {
        bytes.data = lua_tolstring(L, 2, &bytes.size);
    } else {
        throw ScriptError("file:write takes a text, a picture or a file");
    }
    files.claim(file.name);
    return files.writeBytes(L, file.name, std::move(bytes), 0);
}

int ScriptFiles::writeFile(lua_State* L, const std::string& name, const File& from) {
    return perform(
            L, "file:write with a file", false,
            [to = name, name = from.name, chosen = from.chosen](Shared& files) { return files.copy(name, chosen, to); },
            [](lua_State*) { return 0; });
}

int ScriptFiles::writeBytes(lua_State* L, const std::string& name, Bytes bytes, size_t from) {
    const auto [text, isNew] = waiting.try_emplace(name);  // Also an empty text makes the file
    const size_t size = std::min(bytes.size - from, limits.buffer - waitingBytes);
    text->second.append(bytes.data + from, size);
    waitingBytes += size + (isNew ? name.size() + FILE_COST : 0);
    from += size;
    if (waitingBytes < limits.buffer) {
        return 0;
    }
    // The text of the script is not for the thread: it is gone if the job ends meanwhile
    return perform(L, "file:write", true, {},
                   [self = shared_from_this(), name, bytes = std::move(bytes), from](lua_State* state) {
                       return from == bytes.size ? 0 : self->writeBytes(state, name, bytes, from);
                   });
}

void ScriptFiles::claim(const std::string& name) {
    for (size_t end = 0; end != std::string::npos;) {
        end = name.find('/', end + 1);
        const std::string part = name.substr(0, end);
        std::string small = part;
        if (g_utf8_validate(part.data(), static_cast<gssize>(part.size()), nullptr)) {
            // An accent can be a letter of its own or not: on macOS that is the same name
            const auto split = util::OwnedCString::assumeOwnership(
                    g_utf8_normalize(part.data(), static_cast<gssize>(part.size()), G_NORMALIZE_DEFAULT));
            small = util::OwnedCString::assumeOwnership(g_utf8_casefold(split.get(), -1)).get();
        }
        const auto [known, isNew] = spellings.emplace(std::move(small), part);
        if (!isNew && known->second != part) {
            throw ScriptError("file:write: \"" + part + "\" and \"" + known->second +
                              "\" are the same on Windows or macOS");
        }
    }
    ++writes[name];
}

}  // namespace xoj::plugin

#endif
