/*
 * Xournal++
 *
 * A program which a plugin's script runs (xoj.process.run): its functions, and when they are called
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <functional>  // for function
#include <memory>      // for shared_ptr, unique_ptr
#include <optional>    // for optional
#include <string>      // for string

#include "process/BackgroundProcess.h"  // for BackgroundProcess
#include "util/raii/GSourceURef.h"      // for GSourceURef

class LuaFunction;

namespace xoj::plugin {

/// The plugin owns it: destroying it kills the program, and nothing is called any more
class ScriptProcess {
public:
    /// What it needs of its plugin
    struct Host {
        std::function<bool()> isFree;  ///< Whether a function of the script can be called now
        /// Calls deliver() of this object again when that may be so, unless it is gone by then
        std::function<void(xoj::util::GSourceURef&)> deliverLater;
        std::function<void(const LuaFunction&, const BackgroundProcess::Result&)> tell;  ///< Calls onDone
        std::function<void()> over;  ///< The plugin lets go of this object, which destroys it
    };

    /// @return nullptr, with the reason in `error`, if the program cannot be started
    static std::unique_ptr<ScriptProcess> start(const BackgroundProcess::Request& request,
                                                std::shared_ptr<const LuaFunction> onDone, Host host,
                                                std::string& error);

    /// Tells the script what there is to tell, if it can be told now
    void deliver();

private:
    ScriptProcess(std::shared_ptr<const LuaFunction> onDone, Host host);

    std::shared_ptr<const LuaFunction> onDone;
    Host host;
    std::unique_ptr<BackgroundProcess> running;       ///< Kills the program when destroyed
    std::optional<BackgroundProcess::Result> result;  ///< Which waits to be told
    xoj::util::GSourceURef retry;
};

}  // namespace xoj::plugin

#endif
