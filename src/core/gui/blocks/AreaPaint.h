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
/// So many paintings run beside the main thread at once; the others wait. One which is given up counts until its thread
/// is done, so that a script cannot heap them up
constexpr size_t MOST_BESIDE = 4;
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

    // The result
    xoj::util::CairoSurfaceSPtr pixels;  ///< Empty if it was not finished
    std::chrono::milliseconds took{0};
};

/// Paints in this thread, up to `budget` or until it is cancelled
void paint(PaintJob& job);

/// Whether painting it is cheap enough to be tried in the main thread
bool isCheap(const Drawing& drawing);

/// Paints in a thread of its own and calls `done` in the main loop afterwards, also if it was given up
void paintBeside(std::shared_ptr<PaintJob> job, std::function<void()> done);

/// How many paintings beside the main thread have not ended
size_t countPaintingsBeside();

namespace test {
/// Called in the painting thread before each painting beside the main thread
void setBeforePainting(std::function<void()> hook);
void setPaintBudget(std::chrono::milliseconds budget);
}  // namespace test
/// PAINT_BUDGET, or what a test has set
std::chrono::milliseconds paintBudget();

}  // namespace xoj::blocks
