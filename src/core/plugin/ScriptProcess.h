/*
 * Xournal++
 *
 * A program which a plugin's script runs (xoj.process.run): its functions, and when they are called
 *
 * The output which a function of the script listens to is handed on in turns: after a turn of TURN the application has
 * at least as long for itself as the turn took, the output and the errors one after the other. What waits meanwhile is
 * bounded, and then the program waits.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <chrono>      // for milliseconds
#include <cstdint>     // for int64_t
#include <functional>  // for function
#include <memory>      // for shared_ptr, unique_ptr
#include <optional>    // for optional
#include <string>      // for string

#include "process/BackgroundProcess.h"  // for BackgroundProcess
#include "process/OutputSink.h"         // for CutOutput, Piece
#include "util/raii/GSourceURef.h"      // for GSourceURef

class LuaFunction;

namespace xoj::plugin {

/// The plugin owns it: destroying it kills the program, and nothing is called any more
class ScriptProcess {
public:
    static constexpr std::chrono::milliseconds TURN{8};
    /// After so many failures of its functions in a row the program is stopped
    static constexpr int MAX_FAILURES = 3;

    /// The functions of the script. Each may be empty
    struct Functions {
        std::shared_ptr<const LuaFunction> onDone;
        std::shared_ptr<const LuaFunction> onLine;  ///< Not together with onOutput
        std::shared_ptr<const LuaFunction> onOutput;
        std::shared_ptr<const LuaFunction> onErrorLine;
    };

    /// What it needs of its plugin
    struct Host {
        std::function<bool()> isFree;  ///< Whether a function of the script can be called now
        /// Calls resumeDelivery() of this object when that may be so, unless it is gone by then
        std::function<void(xoj::util::GSourceURef&)> deliverLater;
        /// Calls a function which listens to output, `isLine` with whether it was cut. false if it failed
        std::function<bool(const LuaFunction&, const Piece&, bool isLine, bool report)> call;
        std::function<void(const LuaFunction&, const BackgroundProcess::Result&)> tell;  ///< Calls onDone
        std::function<void()> over;  ///< The plugin lets go of this object, which destroys it
    };

    /// @return nullptr, with the reason in `error`, if the program cannot be started
    static std::unique_ptr<ScriptProcess> start(BackgroundProcess::Request request, Functions functions, Host host,
                                                std::string& error);

    /// process:stop(): no more output comes, the program is asked to end, and onDone is called
    void stop();
    void resumeDelivery();
    BackgroundProcess::Written write(std::string bytes) { return running->write(std::move(bytes)); }
    void closeInput() { running->closeInput(); }

    /// For the plugin manager
    void setStarted(std::string program, int64_t time) {
        name = std::move(program);
        since = time;
    }
    const std::string& getName() const { return name; }
    int64_t getStartTime() const { return since; }
    bool isStopping() const { return stopping; }
    /// The program is gone, and only the telling is left
    bool hasEnded() const { return result.has_value(); }

private:
    ScriptProcess(Functions functions, Host host);

    /// One stream which a function listens to
    struct Listener {
        std::shared_ptr<const LuaFunction> run;
        std::shared_ptr<CutOutput> sink;
        bool lines = false;
    };

    /// Delivers from the main loop, unless that is waited for already
    void wake();
    void later(unsigned ms);
    /// One turn
    void deliver();
    Listener* listenerWithPiece();

    std::shared_ptr<const LuaFunction> onDone;
    Listener out;
    Listener err;
    Host host;
    std::unique_ptr<BackgroundProcess> running;       ///< Kills the program when destroyed
    std::optional<BackgroundProcess::Result> result;  ///< Which waits to be told
    xoj::util::GSourceURef turn;                      ///< Of the next one
    bool waitingForFree = false;
    bool inTurn = false;
    bool stopping = false;  ///< stop() was called
    std::string name;       ///< Of the program
    int64_t since = 0;
    bool errIsNext = false;
    int failures = 0;  ///< In a row
    /// A function of the script may end this object: it is gone when this has expired
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
};

}  // namespace xoj::plugin

#endif
