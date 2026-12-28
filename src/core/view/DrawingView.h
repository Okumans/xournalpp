/*
 * Xournal++
 *
 * Paints a Drawing
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "view/View.h"  // for Context

class Drawing;

namespace xoj::view {

/**
 * Paints the drawing in page coordinates, on the canvas, in an export and on a printer: texts stay texts, lines stay
 * lines. Safe on any thread, also for one drawing on several threads at once.
 */
void drawDrawing(const Drawing& drawing, const Context& ctx);

}  // namespace xoj::view
