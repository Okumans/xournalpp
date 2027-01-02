/*
 * Xournal++
 *
 * The widget of a drawing area: it asks for the drawing before a frame, only while it is in sight, and keeps the pixels
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>     // for array
#include <chrono>    // for milliseconds
#include <memory>    // for shared_ptr
#include <optional>  // for optional
#include <string>    // for string

#include <gtk/gtk.h>  // for GtkWidget, GdkTexture

#include "model/Drawing.h"  // for Drawing

#include "AreaPainter.h"  // for AreaLook, AreaPainter
#include "Block.h"        // for BlockState

namespace xoj::blocks {

/// What the author has said about the size. Without both the area takes the room which is left
struct AreaSize {
    std::optional<double> height;
    std::optional<double> aspect;  ///< Width divided by height
};

/// What an area keeps while its block is there, also without a widget: a new one paints it without asking again
class AreaState final: public BlockState {
public:
    std::shared_ptr<const AreaPainter> painter;
    std::shared_ptr<const Drawing> drawing;
    std::string words;
    std::string error;
    bool wanted = true;  ///< The content was set or a redraw asked for: it is to be drawn again
    /// It could not be drawn or painted. Nothing is tried again until it is wanted
    bool failed = false;
    std::optional<AreaLook> look;  ///< What it was drawn for
    std::chrono::milliseconds lastPaint{0};
    /// Its plugin has too many pixels. It is painted as soon as some are let go
    bool noRoom = false;
    std::string noted;         ///< The problem which was last written to the log
    std::string notedOverlay;  ///< The overlay problem which was last written to the log
    /// Input callback error remembered per handler, shown once until that handler succeeds
    std::array<std::string, static_cast<size_t>(AreaHandler::TICK) + 1> lastInputErrors;
    bool notedNoWords = false;
    bool notedSlow = false;
    uint64_t redrawSerial = 0;
    bool drawnForHover = false;  ///< True if hover itself asked for the pending draw
    bool tickFailed = false;     ///< Tick failed once: stays off until setContent replaces the block

    bool redraw() override {
        wanted = true;
        drawnForHover = false;
        ++redrawSerial;
        return true;
    }
};

GtkWidget* newDrawingArea(std::shared_ptr<AreaState> state);
/// The block says something new: its label, size, cursor, or the state is wanted
void updateDrawingArea(GtkWidget* area, const std::string& label, const AreaSize& size, const std::string& cursor = {});
/// Looks before the next frame whether something is to be drawn or painted
void pokeDrawingArea(GtkWidget* area);

/// For tests
namespace test {
/// The pixels which the area shows, or nullptr
GdkTexture* areaTexture(GtkWidget* area);
/// The pixels of the layer painted over the drawing, or nullptr
GdkTexture* areaOverlayTexture(GtkWidget* area);
/// Origin of the overlay texture in logical pixels of the area
void areaOverlayOrigin(GtkWidget* area, int& x, int& y);
/// Simulated pinch and wheel gestures (when no touchscreen/XTest hardware is available)
void areaPinchBegin(GtkWidget* area, double cx, double cy);
void areaPinchChange(GtkWidget* area, double scale, double cx, double cy);
void areaPinchEnd(GtkWidget* area);
bool areaWheel(GtkWidget* area, double dy, bool ctrl, double x, double y);
/// The message shown in place of the drawing, or empty
std::string areaError(GtkWidget* area);
bool areaIsPainting(GtkWidget* area);
/// Areas which exist, on screen or not
size_t countAreas();
/// As on a screen with this scale. 0: the real one
void setAreaScale(double scale);
/// GdkToplevelState flags as if the window had them too. The surface's "notify::state" is for the test to send
void setWindowState(int state);
/// How long an area out of sight keeps its pixels
void setKeepUnseen(std::chrono::milliseconds time);
void setMaxTextureBytes(size_t bytes);
/// The pixels which all areas count against the limits
size_t claimedBytes();
/// As if the system asked for high contrast
void setHighContrast(bool high);
}  // namespace test

}  // namespace xoj::blocks
