/*
 * Xournal++
 *
 * Per-window clock for drawing area `tick` callbacks and the shared 1/3 time budget
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <chrono>      // for steady_clock
#include <functional>  // for function
#include <optional>    // for optional

#include <gtk/gtk.h>  // for GtkWidget

#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "AreaPointer.h"  // for AreaInputHost
#include "AreaQueue.h"    // for AreaQueue

namespace xoj::blocks {

class AreaTicker;

/**
 * One clock per GtkRoot (window). Drives `tick` for all visible drawing areas in round-robin order and enforces the
 * shared time limit: after area work taking t > 6 ms, no area runs for 2*t. Attaches no frame tick or timer while no
 * area asks for `tick` and none is waiting on cooldown.
 */
class AreaClock final {
public:
    static constexpr auto QUIET_THRESHOLD = std::chrono::milliseconds(6);
    static constexpr double MAX_TICK_DT = 0.1;
    /// A turn ends when its work is done, or after this if no frame comes for it
    static constexpr auto LONGEST_TURN = std::chrono::milliseconds(100);

    /// Records synchronous work done by an area in this window (draw, short paint, tick, move, hover or zoom). Not for
    /// `press`, `release`, `key` and the like: they do not wait, so a held key would put off all others for ever, and
    /// `release` and `key` may take seconds in the app
    static void recordWork(GtkWidget* widget, std::chrono::steady_clock::duration took);
    /// If the window's areas are in cooldown, schedules `wake` when it ends and returns true
    /// @param wake returns false if the area does not need its turn any more
    /// @param who waits: once for each, however often it asks
    static bool deferIfQuiet(GtkWidget* widget, const void* who, std::function<bool()> wake);

private:
    friend class AreaTicker;

    explicit AreaClock(GtkRoot* root);
    ~AreaClock();

    static AreaClock* existing(GtkRoot* root);
    static AreaClock* ensure(GtkRoot* root);

    void add(AreaTicker* ticker);
    void remove(AreaTicker* ticker);
    void noteWork(std::chrono::steady_clock::duration took);
    bool defer(const void* key, std::function<bool()> wake);
    void enterQuiet(std::chrono::steady_clock::time_point now, std::chrono::steady_clock::duration pause);
    void scheduleQuietTimer(std::chrono::steady_clock::time_point now);
    /// After a pause: the drawing which waits longest, and the ticks, in turns. All at once, the first would use up the
    /// time of the others, always the same ones: a frame runs the ticks before the drawings
    void nextTurn();
    void endTurnIn(std::chrono::milliseconds wait);
    void ensureFrameTick();
    void stopFrameTick();
    void onFrame();
    void onRootDestroyed();

    GtkRoot* root;
    std::vector<AreaTicker*> entries;
    size_t cursor = 0;
    std::vector<std::pair<const void*, std::function<bool()>>> quietWaiters;
    const void* drawsNow = nullptr;  ///< The area whose turn it is
    bool drewLast = false;           ///< The last turn was one of a drawing

    std::chrono::steady_clock::time_point quietUntil{};
    std::chrono::steady_clock::duration recentWork{};
    gint64 workFrame = -1;

    guint frameTick = 0;
    xoj::util::GSourceURef quietTimer;
    gulong destroySignal = 0;
    xoj::util::AliveFlag alive;
};

/// Per-area registration with the window's AreaClock
class AreaTicker final {
public:
    AreaTicker(GtkWidget* widget, const AreaInputHost& host, AreaQueue& queue);
    ~AreaTicker();

    AreaTicker(const AreaTicker&) = delete;
    AreaTicker& operator=(const AreaTicker&) = delete;

    void setSeen(bool isSeen);
    void sync();
    void unmapped();
    void detach();

private:
    friend class AreaClock;

    bool runOneTick(std::chrono::steady_clock::time_point now);
    void unregister();

    GtkWidget* const widget;
    const AreaInputHost& host;
    AreaQueue& queue;

    bool seen = false;
    bool waitingForFree = false;
    GtkWidget* clockRoot = nullptr;
    std::optional<std::chrono::steady_clock::time_point> lastTick;
    xoj::util::GSourceURef freeRetry;
    xoj::util::AliveFlag alive;
};

}  // namespace xoj::blocks
