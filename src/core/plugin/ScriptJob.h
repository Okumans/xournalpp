/*
 * Xournal++
 *
 * A function of a plugin's script which works for a long time, in slices, so that the window does not freeze
 *
 * It runs as a coroutine. The hook of ScriptClock pauses it when a slice is over, and it goes on from the main loop in
 * the same instruction: the script does not notice. Lua allows that only where nothing but Lua is between the job and
 * the instruction. What cannot be cut: a function which string.gsub, table.sort, load, require or tostring calls, the
 * body of a coroutine of the script from one yield to the next, and one call of a C function. The time limit of
 * ScriptClock applies to each slice, and so ends these.
 *
 * A function of the application can wait, see wait(): the job pauses until something has happened.
 *
 * It knows Lua only, not the plugin and not what it works for. While it is there, the rest of the plugin's script
 * should not run between its slices, see Plugin::startJob().
 *
 * If a function of the application runs a main loop during a slice, other calls of the script can come in between. The
 * limit of memory and the end of the job do not apply to these.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <chrono>      // for milliseconds
#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for unique_ptr, shared_ptr
#include <optional>    // for optional
#include <string>      // for string

#include "ScriptClock.h"   // for ScriptClock
#include "ScriptMemory.h"  // for ScriptMemory

extern "C" {
#include <lua.h>  // for lua_State, lua_KContext
}

namespace xoj::plugin {

class ScriptJob final: private ScriptClock::Watcher {
public:
    struct Limits {
        ScriptClock::Clock::duration slice = std::chrono::milliseconds(8);
        /// For all that the state of the plugin holds, while a slice runs. It may hold a quarter more for a while: only
        /// a collection of the garbage tells what it needs. So a higher limit costs more time
        size_t memory = size_t{1} << 30;
    };

    enum class End {
        DONE,
        FAILED,  ///< With the error of the script, or what fail() got
        CANCELLED,
        TOO_LONG,  ///< Something which cannot be cut took longer than the plugin may run
        TOO_MUCH_MEMORY,
    };

    struct Host {
        /// Runs a piece of the script with all that belongs to a call: rights, origin, clock. Takes it back afterwards
        std::function<void(const std::function<void()>&)> run;
        /// step() is to be called from the main loop. May be asked again before that happened
        std::function<void()> schedule;
        /// Called once, however it ends, and after the script has let go of everything. May destroy the job. Its
        /// garbage is still there, see ScriptCollector
        std::function<void(End, const std::string& message)> over;
    };

    /**
     * Begins with the first step(), which it asks for.
     * @param L the main state of the script. Like the others it has to be there for as long as this object
     * @param push puts the function and its arguments on the stack and returns the number of arguments. Runs in the
     *             first slice, and may throw
     */
    ScriptJob(lua_State* L, ScriptClock& clock, ScriptMemory& memory, Limits limits,
              std::function<int(lua_State*)> push, Host host);
    /// Cancels it, but `over` is not called
    ~ScriptJob();
    ScriptJob(const ScriptJob&) = delete;
    ScriptJob& operator=(const ScriptJob&) = delete;

    /// Runs a slice, if it does not wait, or the end which fail() has asked for. Not from inside a call of the script
    void step();
    /// Ends it now, or as soon as the slice which runs has returned to the hook
    void cancel();
    /// Ends it as FAILED, with the next step() at the latest: also from inside a call of the script. The first reason
    /// counts, whatever comes afterwards
    void fail(std::string message);
    bool isRunning() const { return running; }
    /// It is decided that it ends, and how
    bool isEnding() const { return ending.has_value(); }

    /// Calls a function of the application, also outside of a job: an exception becomes a Lua error, and it can wait
    static int call(lua_State* L, lua_CFunction function);

    // For these functions

    /// What such a function returns, instead of a number of results, to end its part of the slice
    static constexpr int PAUSE = -1;
    /// Ends the waiting. May be called at once or later, from the main thread, more than once and after the job
    using Wake = std::function<void()>;
    /// Runs when the job goes on, with the stack which the function left. Returns the number of results, or waits again
    using Finish = std::function<int(lua_State*)>;

    /**
     * To be used as `return ScriptJob::wait(...)`. Throws if the script cannot pause here.
     * @param name of the function, for that error
     * @param start starts what is waited for. If it throws, that is the error of the function
     * @param finish is destroyed when it has run, or when the job ends before: what it holds is let go then. Only if
     *               it raises an error of Lua itself, and no exception, it stays until the next pause
     */
    static int wait(lua_State* L, const char* name, const std::function<void(Wake)>& start, Finish finish);
    static bool canWait(lua_State* L);
    /// To be used as `return ScriptJob::fail(...)`. The job cannot catch it. In another function of the script, between
    /// two slices or during one, it is an error for that one, and the job ends afterwards. Throws if there is no job
    static int fail(lua_State* L, std::string message);

private:
    /// The function has returned PAUSE: does it. No C++ object may be alive
    static int pause(lua_State* L);
    static ScriptJob* of(lua_State* L);
    /// The first function of the coroutine
    static int enter(lua_State* L);
    /// The only function in the program with which Lua goes on after a pause. Lua calls it directly: it is guarded
    static int resumed(lua_State* L, int status, lua_KContext context);

    Answer look(lua_State* L, bool isCount, bool expired) override;
    const char* whyStopped() const override { return stopText.c_str(); }
    void nestedCallBegins() override;
    void nestedCallEnds() override;

    bool mayPause(lua_State* L) const;
    /// Whether another function of the script has resumed the coroutine
    bool isResumedByOthers() const;
    /// At the end of a slice
    bool needsTooMuchMemory();
    void end(End how, std::string message = {});
    void slice();
    /// Lets go of the coroutine. Variables with __close are closed
    /// @param failed whether it has ended with an error, which is the reason if there is no other
    void close(bool failed);
    /// After a slice: tells the end, or asks for the next one. This object may be gone afterwards
    void settle();

    struct Waiting {
        Finish finish;
        std::shared_ptr<bool> woken = std::make_shared<bool>(false);
    };

    lua_State* const L;
    lua_State* coroutine = nullptr;  ///< nullptr when the job is over
    int reference;                   ///< Of the coroutine, in the registry
    ScriptClock& clock;
    ScriptMemory& memory;
    const Limits limits;
    std::function<int(lua_State*)> push;
    Host host;

    ScriptClock::Clock::time_point sliceEnd;
    bool running = false;              ///< A slice
    int nested = 0;                    ///< Other calls of the script during the slice
    bool closing = false;              ///< The script closes its variables
    bool returned = false;             ///< The function has come to its end
    bool paused = false;               ///< The slice has ended with a pause of ours
    bool strayYield = false;           ///< It has ended with a coroutine.yield() of the script
    std::optional<End> ending;         ///< Decided. The first reason counts
    std::string message;               ///< For Host::over
    std::string stopText;              ///< The error at the next look
    std::unique_ptr<Waiting> next;     ///< Of the function which runs now
    std::unique_ptr<Waiting> waiting;  ///< What the job waits for, or has waited for in this slice
};

}  // namespace xoj::plugin

#endif
