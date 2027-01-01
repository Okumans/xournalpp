/*
 * Xournal++
 *
 * Paints a Drawing
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function

#include "view/View.h"  // for Context

class Drawing;

namespace xoj::view {

/**
 * Paints the drawing in page coordinates, on the canvas, in an export and on a printer: texts stay texts, lines stay
 * lines. Safe on any thread, also for one drawing on several threads at once.
 */
/// @param goOn asked between items, and between the pieces of a long line; false stops the painting there
/// @return whether all was painted
bool drawDrawing(const Drawing& drawing, const Context& ctx, const std::function<bool()>& goOn = {});

}  // namespace xoj::view
