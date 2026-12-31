#include "ScriptJob.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <utility>  // for move, exchange

#include "ScriptError.h"  // for ScriptError, callGuarded, errorMessage

namespace xoj::plugin {

namespace {
constexpr const char* REGISTRY_KEY = "Xournalpp_Job";
/// For what the script does when its job ends: its variables with __close
constexpr auto CLOSE_LIMIT = std::chrono::milliseconds(200);

int resume(lua_State* coroutine, lua_State* from) {
#if LUA_VERSION_NUM >= 504
    int results = 0;
    const int status = lua_resume(coroutine, from, 0, &results);
#else
    const int status = lua_resume(coroutine, from, 0);
    const int results = status == LUA_YIELD ? lua_gettop(coroutine) : 0;
#endif
    if (status == LUA_YIELD) {
        lua_pop(coroutine, results);
    }
    return status;
}
}  // namespace

ScriptJob::ScriptJob(lua_State* L, ScriptClock& clock, ScriptMemory& memory, Limits limits,
                     std::function<int(lua_State*)> push, Host host):
        L(L),
        coroutine(lua_newthread(L)),
        reference(luaL_ref(L, LUA_REGISTRYINDEX)),
        clock(clock),
        memory(memory),
        limits(limits),
        push(std::move(push)),
        host(std::move(host)) {
    lua_pushlightuserdata(L, this);
    lua_setfield(L, LUA_REGISTRYINDEX, REGISTRY_KEY);
    lua_pushcfunction(coroutine, enter);
    clock.setWatcher(this);
    this->host.schedule();
}

ScriptJob::~ScriptJob() {
    if (coroutine) {
        end(End::CANCELLED);
        host.run([this]() { close(false); });
    }
}

ScriptJob* ScriptJob::of(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, REGISTRY_KEY);
    auto* self = static_cast<ScriptJob*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return self;
}

int ScriptJob::enter(lua_State* L) {
    const int count = callGuarded(L, [L]() { return of(L)->push(L); });
    // With a continuation, or the function could not pause
    lua_callk(L, count, 0, 0, [](lua_State*, int, lua_KContext) { return 0; });
    return 0;
}

void ScriptJob::step() {
    if (!coroutine || running || closing || (waiting && !*waiting->woken)) {
        return;
    }
    host.run([this]() { slice(); });
    settle();
}

void ScriptJob::slice() {
    paused = false;
    running = true;
    sliceEnd = clock.now() + limits.slice;
    memory.setLimit(limits.memory);
    ScriptClock::setHook(coroutine, ScriptClock::INSTRUCTIONS);
    const int status = resume(coroutine, L);
    // Whoever else resumes it is stopped in the next instruction, see look()
    ScriptClock::setHook(coroutine, 1);
    const bool tooMuch = memory.wasExceeded();
    memory.setLimit(0);
    running = false;

    if (tooMuch) {
        end(End::TOO_MUCH_MEMORY);
    }
    if (clock.isExpired()) {
        end(End::TOO_LONG);
    }
    if (status == LUA_OK) {
        end(End::DONE);
    }
    const bool failed = status != LUA_OK && status != LUA_YIELD;
    if (ending || failed) {
        close(failed);
    } else if (!paused) {
        strayYield = true;
    }
}

void ScriptJob::settle() {
    if (!coroutine) {
        // It may destroy this object
        const auto over = std::exchange(host.over, {});
        if (over) {
            over(*ending, std::string(message));
        }
    } else if (!waiting || *waiting->woken) {
        host.schedule();
    }
}

void ScriptJob::cancel() {
    if (!coroutine) {
        return;
    }
    end(End::CANCELLED);
    if (running || closing) {
        return;  // The slice sees it
    }
    host.run([this]() { close(false); });
    settle();
}

void ScriptJob::end(End how, std::string text) {
    if (!ending) {
        ending = how;
        message = std::move(text);
        stopText = message.empty() ? "the job was ended" : message;
        ScriptClock::setHook(coroutine, 1);
    }
}

void ScriptJob::close(bool failed) {
    closing = true;
    {
        const ScriptClock::OwnLimit limit(clock, CLOSE_LIMIT);
        ScriptClock::setHook(coroutine, ScriptClock::INSTRUCTIONS);
        failed = failed && !ending;
        if (failed) {
            // A copy: closing needs the error, and forgets it before Lua 5.4.3
            lua_checkstack(coroutine, 1);
            lua_pushvalue(coroutine, -1);
            lua_xmove(coroutine, L, 1);
        }
#if LUA_VERSION_NUM >= 504
#if LUA_VERSION_NUM >= 505 || LUA_VERSION_RELEASE_NUM >= 50406
        const int status = lua_closethread(coroutine, L);
#else
        const int status = lua_resetthread(coroutine);
#endif
        if (failed && status != LUA_OK) {
            // It may be another one, of a variable which was closed
            lua_xmove(coroutine, L, 1);
            lua_replace(L, -2);
        }
#else
        // Lua 5.3 cannot close it. If the script has kept it and resumes it, it does not come far
        lua_sethook(
                coroutine, [](lua_State* state, lua_Debug*) { luaL_error(state, "the job was ended"); },
                LUA_MASKCALL | LUA_MASKRET | LUA_MASKCOUNT, 1);
#endif
        if (failed) {
            // May run a function of the script
            std::string text = errorMessage(L);
            lua_pop(L, 1);
            ending = End::FAILED;
            message = std::move(text);
        }
        luaL_unref(L, LUA_REGISTRYINDEX, reference);
        // What it has made may be as much as the limit, and nothing would collect it while the plugin does nothing.
        // Protected: in Lua 5.3 a function for __gc can raise an error
        lua_pushcfunction(L, [](lua_State* state) {
            lua_gc(state, LUA_GCCOLLECT, 0);
            return 0;
        });
        if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
            lua_pop(L, 1);
        }
    }
    clock.setWatcher(nullptr);
    lua_pushnil(L);
    lua_setfield(L, LUA_REGISTRYINDEX, REGISTRY_KEY);
    coroutine = nullptr;
    closing = false;
    next.reset();
    waiting.reset();
    push = {};
}

bool ScriptJob::mayPause(lua_State* state) const {
    return running && state == coroutine && lua_isyieldable(state) != 0;
}

auto ScriptJob::look(lua_State* state, bool isCount, bool expired) -> Answer {
    if (closing) {
        return Answer::GO_ON;
    }
    if (!running) {
        // Another function of the script has resumed the job, which only the application does
        stopText = "a job cannot be resumed";
        return state == coroutine ? Answer::STOP : Answer::GO_ON;
    }
    if (!ending && memory.isExceeded(state)) {
        end(End::TOO_MUCH_MEMORY);
    }
    if (expired && state == coroutine) {
        end(End::TOO_LONG);
    }
    const bool pausable = mayPause(state);
    if (ending && !pausable) {
        return Answer::STOP;
    }
    if (ending) {
        // Without an error: that would leave variables with __close, whose functions could not run
        paused = isCount;
        return isCount ? Answer::PAUSE : Answer::LOOK_NEXT;
    }
    if (strayYield && state == coroutine) {
        // What coroutine.yield() does outside of a coroutine
        strayYield = false;
        stopText = "attempt to yield from outside a coroutine";
        return Answer::STOP;
    }
    if (expired || !pausable || clock.now() < sliceEnd) {
        return Answer::GO_ON;
    }
    if (!isCount) {
        return Answer::LOOK_NEXT;
    }
    // A function which has waited in this slice has returned, or the job could not be paused here
    waiting.reset();
    paused = true;
    return Answer::PAUSE;
}

bool ScriptJob::canWait(lua_State* L) {
    const ScriptJob* self = of(L);
    return self && self->mayPause(L);
}

int ScriptJob::wait(lua_State* L, const char* name, const std::function<void(Wake)>& start, Finish finish) {
    ScriptJob* self = of(L);
    if (!self || !self->running) {
        throw ScriptError(std::string(name) + " waits, and only a running job can do that");
    }
    if (!self->mayPause(L)) {
        throw ScriptError(std::string(name) + " waits and cannot be used inside of a coroutine, onLine, or a function "
                                              "which string.gsub or table.sort calls");
    }
    auto wanted = std::make_unique<Waiting>(Waiting{std::move(finish)});
    start([self, weak = std::weak_ptr(wanted->woken)]() {
        // The job holds it: as long as it is there, so is the job
        const auto woken = weak.lock();
        if (woken && !std::exchange(*woken, true) && self->waiting && self->waiting->woken == woken && !self->running) {
            self->host.schedule();
        }
    });
    self->next = std::move(wanted);
    return PAUSE;
}

int ScriptJob::fail(lua_State* L, std::string message) {
    ScriptJob* self = of(L);
    if (!self || !self->running) {
        throw ScriptError("this job has ended");
    }
    self->end(End::FAILED, std::move(message));
    return PAUSE;
}

int ScriptJob::call(lua_State* L, lua_CFunction function) {
    const int results = callGuarded(L, [=]() { return function(L); });
    return results == PAUSE ? pause(L) : results;
}

int ScriptJob::pause(lua_State* L) {
    ScriptJob* self = of(L);
    if (self->ending && !self->mayPause(L)) {
        // Every further step raises it again, until the script is where it can be left
        ScriptClock::setHook(L, 1);
        lua_pushstring(L, self->stopText.c_str());
        return lua_error(L);
    }
    self->waiting = std::move(self->next);  // The one before has returned
    self->paused = true;
    return lua_yieldk(L, 0, 0, resumed);
}

int ScriptJob::resumed(lua_State* L, int, lua_KContext) {
    const int results = callGuarded(L, [L]() {
        ScriptJob* self = of(L);
        if (!self || !self->running) {
            throw ScriptError("a job cannot be resumed");
        }
        return self->waiting->finish(L);
    });
    return results == PAUSE ? pause(L) : results;
}

}  // namespace xoj::plugin

#endif
