#include "ScriptProcess.h"

#ifdef ENABLE_PLUGINS

#include <utility>  // for move

#include <glib.h>  // for g_timeout_add_full

namespace xoj::plugin {

ScriptProcess::ScriptProcess(Functions functions, Host host):
        onDone(std::move(functions.onDone)), host(std::move(host)) {
    const bool lines = functions.onLine != nullptr;
    out = {lines ? std::move(functions.onLine) : std::move(functions.onOutput), nullptr, lines};
    err = {std::move(functions.onErrorLine), nullptr, true};
    for (Listener* listener: {&out, &err}) {
        if (listener->run) {
            std::unique_ptr<Cutter> cutter;
            if (listener->lines) {
                cutter = std::make_unique<LineCutter>();
            } else {
                cutter = std::make_unique<TextCutter>();
            }
            // The sink calls nothing once the pipe readers are gone, which go with this object
            listener->sink = std::make_shared<CutOutput>(std::move(cutter), [this]() { wake(); });
        }
    }
}

std::unique_ptr<ScriptProcess> ScriptProcess::start(BackgroundProcess::Request request, Functions functions, Host host,
                                                    std::string& error) {
    std::unique_ptr<ScriptProcess> self(new ScriptProcess(std::move(functions), std::move(host)));
    request.out = self->out.sink;
    request.err = self->err.sink;
    self->running = BackgroundProcess::start(
            request,
            // It is destroyed with this object: the pointer is good
            [self = self.get()](BackgroundProcess::Result result) {
                self->result = std::move(result);
                self->wake();
            },
            error);
    return self->running ? std::move(self) : nullptr;
}

void ScriptProcess::stop() {
    stopping = true;
    for (Listener* listener: {&out, &err}) {
        if (listener->sink) {
            listener->sink->discard();
        }
    }
    if (result) {  // It has ended, and only the telling is left
        result->stopped = true;
    } else {
        running->stop();
    }
    wake();
}

void ScriptProcess::wake() {
    if (!turn && !waitingForFree && !inTurn) {
        later(0);
    }
}

void ScriptProcess::later(unsigned ms) {
    // Below the redrawing of the window
    turn = g_timeout_add_full(
            G_PRIORITY_DEFAULT_IDLE, ms,
            +[](gpointer data) -> gboolean {
                auto* self = static_cast<ScriptProcess*>(data);
                self->turn.consume();
                self->deliver();
                return G_SOURCE_REMOVE;
            },
            this, nullptr);
}

void ScriptProcess::resumeDelivery() {
    waitingForFree = false;
    deliver();
}

ScriptProcess::Listener* ScriptProcess::listenerWithPiece() {
    // One after the other: much output must not keep the errors away
    for (Listener* listener: {errIsNext ? &err : &out, errIsNext ? &out : &err}) {
        if (listener->sink && listener->sink->hasPiece()) {
            return listener;
        }
    }
    return nullptr;
}

void ScriptProcess::deliver() {
    if (inTurn || turn) {
        return;
    }
    const std::weak_ptr<bool> here = alive;
    const auto begin = std::chrono::steady_clock::now();
    auto spent = [&]() { return std::chrono::steady_clock::now() - begin; };
    inTurn = true;
    bool called = false;
    while (spent() < TURN && host.isFree()) {
        Listener* listener = listenerWithPiece();
        if (!listener) {
            break;
        }
        errIsNext = listener == &out;
        called = true;
        const Piece piece = *listener->sink->next();
        // Held, and the host's function copied: the script may end the process
        const auto function = listener->run;
        const auto call = host.call;
        const bool ok = call(*function, piece, listener->lines, failures == 0);
        if (here.expired()) {
            return;
        }
        if (ok) {
            failures = 0;
        } else if (++failures >= MAX_FAILURES) {
            stop();
        }
    }
    running->resume();  // Still in the turn: what it brings at once is seen below
    inTurn = false;
    const auto rest = static_cast<unsigned>(std::chrono::ceil<std::chrono::milliseconds>(spent()).count());

    if (listenerWithPiece()) {
        if (host.isFree()) {
            later(rest);
        } else {
            waitingForFree = true;
            host.deliverLater(turn);
        }
    } else if (result) {
        if (onDone && !host.isFree()) {
            waitingForFree = true;
            host.deliverLater(turn);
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
    } else if (called) {
        later(rest);  // The application has its time also when the next piece is not there yet
    }
}

}  // namespace xoj::plugin

#endif
