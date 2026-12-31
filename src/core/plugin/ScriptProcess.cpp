#include "ScriptProcess.h"

#ifdef ENABLE_PLUGINS

#include <utility>  // for move

namespace xoj::plugin {

ScriptProcess::ScriptProcess(std::shared_ptr<const LuaFunction> onDone, Host host):
        onDone(std::move(onDone)), host(std::move(host)) {}

std::unique_ptr<ScriptProcess> ScriptProcess::start(const BackgroundProcess::Request& request,
                                                    std::shared_ptr<const LuaFunction> onDone, Host host,
                                                    std::string& error) {
    std::unique_ptr<ScriptProcess> self(new ScriptProcess(std::move(onDone), std::move(host)));
    self->running = BackgroundProcess::start(
            request,
            // It is destroyed with this object: the pointer is good
            [self = self.get()](BackgroundProcess::Result result) {
                self->result = std::move(result);
                self->deliver();
            },
            error);
    return self->running ? std::move(self) : nullptr;
}

void ScriptProcess::deliver() {
    if (!result) {
        return;
    }
    if (onDone && !host.isFree()) {
        host.deliverLater(retry);
        return;
    }
    const auto function = onDone;
    const auto ended = std::move(*result);
    const auto tell = host.tell;
    const auto over = host.over;
    over();  // It is over, and this object with it: the function may start the next program
    if (function) {
        tell(*function, ended);
    }
}

}  // namespace xoj::plugin

#endif
