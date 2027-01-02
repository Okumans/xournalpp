/*
 * Xournal++
 *
 * Per-window clock for drawing area `tick` callbacks and the shared 1/3 time budget
 *
 * @license GNU GPLv2 or later
 */

#include "AreaClock.h"

#include <algorithm>  // for clamp, erase, find, max
#include <cmath>      // for ceil
#include <utility>    // for move

namespace xoj::blocks {
namespace {

constexpr const char* CLOCK_KEY = "xoj-area-clock";

}  // namespace

AreaClock::AreaClock(GtkRoot* root): root(root) {
    destroySignal = g_signal_connect(
            root, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer d) { static_cast<AreaClock*>(d)->onRootDestroyed(); }),
            this);
}

AreaClock::~AreaClock() {
    quietTimer.cancel();
    if (root && destroySignal) {
        g_signal_handler_disconnect(root, destroySignal);
        destroySignal = 0;
    }
    stopFrameTick();
}

AreaClock* AreaClock::existing(GtkRoot* root) {
    return root ? static_cast<AreaClock*>(g_object_get_data(G_OBJECT(root), CLOCK_KEY)) : nullptr;
}

AreaClock* AreaClock::ensure(GtkRoot* root) {
    if (!root) {
        return nullptr;
    }
    if (AreaClock* found = existing(root)) {
        return found;
    }
    auto* made = new AreaClock(root);
    g_object_set_data_full(G_OBJECT(root), CLOCK_KEY, made, +[](gpointer d) { delete static_cast<AreaClock*>(d); });
    return made;
}

void AreaClock::recordWork(GtkWidget* widget, std::chrono::steady_clock::duration took) {
    if (took <= std::chrono::steady_clock::duration::zero()) {
        return;
    }
    if (AreaClock* clock = ensure(gtk_widget_get_root(widget))) {
        clock->noteWork(took);
    }
}

bool AreaClock::deferIfQuiet(GtkWidget* widget, const void* who, std::function<bool()> wake) {
    if (AreaClock* clock = existing(gtk_widget_get_root(widget))) {
        return clock->defer(who, std::move(wake));
    }
    return false;
}

void AreaClock::add(AreaTicker* ticker) {
    if (!root || std::find(entries.begin(), entries.end(), ticker) != entries.end()) {
        return;
    }
    entries.push_back(ticker);
    const auto now = std::chrono::steady_clock::now();
    if (now < quietUntil) {
        scheduleQuietTimer(now);
    } else {
        ensureFrameTick();
    }
}

void AreaClock::remove(AreaTicker* ticker) {
    const auto it = std::find(entries.begin(), entries.end(), ticker);
    if (it == entries.end()) {
        return;
    }
    const auto idx = static_cast<size_t>(it - entries.begin());
    entries.erase(it);
    if (entries.empty()) {
        cursor = 0;
        stopFrameTick();
    } else if (idx < cursor) {
        --cursor;
    } else if (cursor >= entries.size()) {
        cursor = 0;
    }
}

void AreaClock::noteWork(std::chrono::steady_clock::duration took) {
    const auto now = std::chrono::steady_clock::now();
    GdkFrameClock* fc = root ? gtk_widget_get_frame_clock(GTK_WIDGET(root)) : nullptr;
    const gint64 frame = fc ? gdk_frame_clock_get_frame_counter(fc) : -1;
    if (frame != workFrame) {
        workFrame = frame;
        recentWork = std::chrono::steady_clock::duration::zero();
    }
    recentWork += took;
    if (recentWork > QUIET_THRESHOLD) {
        const auto pause = recentWork * 2;
        recentWork = std::chrono::steady_clock::duration::zero();
        enterQuiet(now, pause);
    }
}

bool AreaClock::defer(const void* key, std::function<bool()> wake) {
    const auto now = std::chrono::steady_clock::now();
    const bool quiet = now < quietUntil;
    if (!quiet && drawsNow == key) {
        drawsNow = nullptr;
        endTurnIn(std::chrono::milliseconds(1));
        return false;
    }
    if (!quiet && !drawsNow && quietWaiters.empty()) {
        return false;
    }
    const auto found =
            std::find_if(quietWaiters.begin(), quietWaiters.end(), [&](const auto& w) { return w.first == key; });
    if (found != quietWaiters.end()) {
        found->second = std::move(wake);
    } else {
        quietWaiters.emplace_back(key, std::move(wake));
    }
    scheduleQuietTimer(now);
    return true;
}

void AreaClock::enterQuiet(std::chrono::steady_clock::time_point now, std::chrono::steady_clock::duration pause) {
    const auto until = now + pause;
    if (until > quietUntil) {
        quietUntil = until;
    }
    stopFrameTick();
    quietTimer.cancel();  // it may be one for the end of a turn
    if (!entries.empty() || !quietWaiters.empty()) {
        scheduleQuietTimer(now);
    }
}

void AreaClock::scheduleQuietTimer(std::chrono::steady_clock::time_point now) {
    if (quietTimer || !root) {
        return;
    }
    const auto remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(quietUntil - now).count();
    endTurnIn(std::chrono::milliseconds(std::max<int64_t>(1, remainingMs + 1)));
}

void AreaClock::endTurnIn(std::chrono::milliseconds wait) {
    quietTimer = g_timeout_add(
            static_cast<guint>(wait.count()),
            +[](gpointer d) -> gboolean {
                auto* self = static_cast<AreaClock*>(d);
                self->quietTimer.consume();
                self->nextTurn();
                return G_SOURCE_REMOVE;
            },
            this);
}

void AreaClock::nextTurn() {
    const auto now = std::chrono::steady_clock::now();
    if (now < quietUntil) {
        scheduleQuietTimer(now);
        return;
    }
    recentWork = std::chrono::steady_clock::duration::zero();
    drawsNow = nullptr;
    if (!drewLast || entries.empty()) {
        // One which is gone or hidden by now does not use up a turn
        while (!quietWaiters.empty()) {
            const auto next = std::move(quietWaiters.front());
            quietWaiters.erase(quietWaiters.begin());
            if (next.second()) {
                drewLast = true;
                drawsNow = next.first;
                stopFrameTick();
                endTurnIn(LONGEST_TURN);
                return;
            }
        }
    }
    drewLast = false;
    ensureFrameTick();
    if (!quietWaiters.empty()) {
        endTurnIn(LONGEST_TURN);
    }
}

void AreaClock::ensureFrameTick() {
    if (!frameTick && root && !entries.empty()) {
        frameTick = gtk_widget_add_tick_callback(
                GTK_WIDGET(root),
                +[](GtkWidget*, GdkFrameClock*, gpointer d) -> gboolean {
                    auto* self = static_cast<AreaClock*>(d);
                    self->frameTick = 0;
                    self->onFrame();
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
}

void AreaClock::stopFrameTick() {
    if (frameTick && root) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(root), frameTick);
        frameTick = 0;
    }
}

void AreaClock::onFrame() {
    if (entries.empty()) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now < quietUntil) {
        scheduleQuietTimer(now);
        return;
    }

    const size_t limit = entries.size();
    size_t visited = 0;
    const auto stillHere = alive.token();
    while (visited < limit && !entries.empty()) {
        if (cursor >= entries.size()) {
            cursor = 0;
        }
        AreaTicker* ticker = entries[cursor];
        const auto t0 = std::chrono::steady_clock::now();
        const bool ran = ticker->runOneTick(t0);
        const auto t1 = std::chrono::steady_clock::now();
        if (!stillHere) {
            return;
        }
        ++visited;
        if (cursor < entries.size() && entries[cursor] == ticker) {
            cursor = (cursor + 1) % entries.size();
        }
        if (ran) {
            noteWork(t1 - t0);
            if (t1 < quietUntil) {
                return;
            }
        }
    }
    if (std::chrono::steady_clock::now() >= quietUntil) {
        ensureFrameTick();
        if (!quietWaiters.empty()) {
            endTurnIn(std::chrono::milliseconds(1));
        }
    }
}

void AreaClock::onRootDestroyed() {
    quietTimer.cancel();
    quietWaiters.clear();
    entries.clear();
    frameTick = 0;
    destroySignal = 0;
    root = nullptr;
}

AreaTicker::AreaTicker(GtkWidget* widget, const AreaInputHost& host, AreaQueue& queue):
        widget(widget), host(host), queue(queue) {}

AreaTicker::~AreaTicker() { detach(); }

void AreaTicker::setSeen(bool isSeen) {
    seen = isSeen;
    sync();
}

void AreaTicker::sync() {
    const auto p = host.painter();
    const bool drawFailed = host.isDrawFailed && host.isDrawFailed();
    const bool tickFailed = host.tickFailed && host.tickFailed();
    const bool want =
            seen && !drawFailed && !tickFailed && p && p->has(AreaHandler::TICK) && gtk_widget_get_mapped(widget);
    if (!want) {
        unregister();
        freeRetry.cancel();
        lastTick.reset();
        waitingForFree = false;
        return;
    }

    if (!p->isFree()) {
        unregister();
        lastTick.reset();
        if (!waitingForFree) {
            waitingForFree = true;
            if (!waitUntilAreaFree(p, freeRetry, alive.bind([this]() {
                    waitingForFree = false;
                    sync();
                }))) {
                waitingForFree = false;
            }
        }
        return;
    }

    freeRetry.cancel();
    waitingForFree = false;
    GtkRoot* root = gtk_widget_get_root(widget);
    if (!root) {
        unregister();
        lastTick.reset();
        return;
    }
    if (clockRoot && clockRoot != GTK_WIDGET(root)) {
        unregister();
    }
    if (!clockRoot) {
        clockRoot = GTK_WIDGET(root);
        g_object_add_weak_pointer(G_OBJECT(clockRoot), reinterpret_cast<gpointer*>(&clockRoot));
        lastTick = std::chrono::steady_clock::now();
        AreaClock::ensure(root)->add(this);
    }
}

void AreaTicker::unmapped() {
    seen = false;
    unregister();
    freeRetry.cancel();
    lastTick.reset();
    waitingForFree = false;
}

void AreaTicker::detach() { unmapped(); }

void AreaTicker::unregister() {
    if (!clockRoot) {
        return;
    }
    if (AreaClock* clock = AreaClock::existing(GTK_ROOT(clockRoot))) {
        clock->remove(this);
    }
    g_object_remove_weak_pointer(G_OBJECT(clockRoot), reinterpret_cast<gpointer*>(&clockRoot));
    clockRoot = nullptr;
}

bool AreaTicker::runOneTick(std::chrono::steady_clock::time_point now) {
    const auto p = host.painter();
    const bool drawFailed = host.isDrawFailed && host.isDrawFailed();
    const bool tickFailed = host.tickFailed && host.tickFailed();
    if (!seen || drawFailed || tickFailed || !p || !p->has(AreaHandler::TICK) || !gtk_widget_get_mapped(widget)) {
        unregister();
        lastTick.reset();
        return false;
    }
    if (!p->isFree()) {
        // Wait without spinning frames until the plugin/app is free again
        sync();
        return false;
    }

    double dt = 1.0 / 60.0;
    if (lastTick) {
        dt = std::chrono::duration<double>(now - *lastTick).count();
    }
    lastTick = now;
    dt = std::clamp(dt, 0.0, AreaClock::MAX_TICK_DT);

    AreaEvent e;
    e.dt = dt;
    e.width = gtk_widget_get_width(widget);
    e.height = gtk_widget_get_height(widget);

    const auto stillHere = alive.token();
    const AreaCallResult res = p->call(AreaHandler::TICK, e, nullptr, host.look());
    if (!stillHere) {
        reportIfAreaDied(p, res);
        return true;
    }
    queue.noteCallResult(AreaHandler::TICK, p, res, false);
    if (!res.ok) {
        if (host.tickFailed) {
            host.tickFailed() = true;
        }
        unregister();
        lastTick.reset();
    }
    return res.ran;
}

}  // namespace xoj::blocks
