/*
 * Xournal++
 *
 * Paints the drawing of an area into pixels, in the main thread or beside it, with a limit of time
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>      // for atomic
#include <chrono>      // for milliseconds
#include <functional>  // for function
#include <memory>      // for shared_ptr

#include "util/raii/CairoWrappers.h"  // for CairoSurfaceSPtr

class Drawing;

namespace xoj::blocks {

/// What one area may take, in the painting thread, before it is given up
constexpr std::chrono::milliseconds PAINT_BUDGET{2000};
/// What the main thread may take to paint an area itself, so that what is dragged sticks to the pointer
constexpr std::chrono::milliseconds PAINT_AT_ONCE{8};
/// More steps and items are painted beside the main thread without trying
constexpr size_t STEPS_AT_ONCE = 3000;
/// So many paintings run beside the main thread at once, each on a thread which stays for the next one; the others
/// wait. One which is given up counts until its thread is done, so that a script cannot heap them up
constexpr size_t MOST_BESIDE = 4;
/// So many of them for one plugin: long ones of one leave room for the others
constexpr size_t MOST_BESIDE_OF_ONE = 2;
/// The textures of all areas of one plugin together
constexpr size_t MAX_TEXTURE_BYTES = size_t{64} << 20;

/// One painting. The painting thread holds only this: whoever asked may be gone when it is done
struct PaintJob {
    std::shared_ptr<const Drawing> drawing;
    int width = 0;  ///< In pixels of the interface
    int height = 0;
    double scale = 1;  ///< Pixels of the screen for one of them
    std::chrono::milliseconds budget = PAINT_BUDGET;
    std::atomic<bool> cancelled{false};
    const void* owner = nullptr;  ///< Whose place it takes

    // The result
    xoj::util::CairoSurfaceSPtr pixels;  ///< Empty if it was not finished
    std::chrono::milliseconds took{0};
    bool noMemory = false;  ///< There was none for the pixels
};

/// Paints in this thread, up to `budget` or until it is cancelled
void paint(PaintJob& job);

/// Outcome of painting an overlay in the main thread
enum class OverlayStatus : uint8_t { OK, EMPTY, TOO_HEAVY, TOO_SLOW, NO_MEMORY };

/// The pixels of the layer over a drawing: only the box of its items clipped to the area
struct OverlayPaint {
    xoj::util::CairoSurfaceSPtr pixels;
    OverlayStatus status = OverlayStatus::EMPTY;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};
/// Bounding box of `drawing` clipped to [0, areaWidth] x [0, areaHeight] in logical pixels; false if empty
bool overlayBox(const Drawing& drawing, int areaWidth, int areaHeight, double scale, int& x, int& y, int& w, int& h);
/// Paints only the clipped box of `drawing` into a surface for the overlay texture
OverlayPaint paintOverlay(const Drawing& drawing, int areaWidth, int areaHeight, double scale);

/// Whether painting it is cheap enough to be tried in the main thread
bool isCheap(const Drawing& drawing);

/**
 * Paints in a thread beside and calls `done` in the main loop afterwards, also if it was given up.
 * @return false if there is no thread for it: `done` is not called then
 */
bool paintBeside(std::shared_ptr<PaintJob> job, std::function<void()> done);

/// How many paintings beside the main thread have not ended: those of `owner`, or all
size_t countPaintingsBeside(const void* owner = nullptr);

/**
 * Tells the paintings to stop and waits for their threads. For the end of the program, before exit(): not from a static
 * destructor, which on Windows can wait for ever for a thread which makes its first static object.
 */
void endPaintings();

namespace test {
/// Called in the painting thread before each painting beside the main thread
void setBeforePainting(std::function<void()> hook);
void setPaintBudget(std::chrono::milliseconds budget);
/// As if no thread could be started
void setNoThreads(bool none);
}  // namespace test
/// PAINT_BUDGET, or what a test has set
std::chrono::milliseconds paintBudget();

}  // namespace xoj::blocks
