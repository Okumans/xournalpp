/*
 * Xournal++
 *
 * Who draws what a drawing area shows
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>      // for atomic
#include <cstddef>     // for size_t
#include <cstdint>     // for uint8_t
#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <optional>    // for optional
#include <string>      // for string

#include "model/Font.h"  // for XojFont

class Drawing;

namespace xoj::blocks {

/// Which input callbacks an area can have
enum class AreaHandler : uint8_t { PRESS, MOVE, RELEASE, CANCEL, HOVER, ZOOM, KEY, KEY_UP, TICK };

/// What pointed at the area
enum class AreaDevice : uint8_t { MOUSE, PEN, ERASER, TOUCH };

/// What a pointer, pen, touch or zoom callback is told
struct AreaEvent {
    double x = 0;
    double y = 0;
    int width = 0;
    int height = 0;
    AreaDevice device = AreaDevice::MOUSE;
    bool shift = false;
    bool control = false;
    bool alt = false;
    double startX = 0;
    double startY = 0;
    double force = 1.0;
    int clicks = 1;
    double factor = 1.0;
    double dx = 0;
    double dy = 0;
    std::string key;
    bool repeated = false;
    double dt = 0;
};

/// What an input callback of an area returns
struct AreaCallResult {
    bool ok = true;
    bool ran = true;  ///< False if the callback could not be run now (busy or owner gone)
    /// For press, move, hover: nullopt keeps the overlay, nullptr removes it, non-null paints it
    std::optional<std::shared_ptr<const Drawing>> overlay;
    std::string error;  ///< Non-empty when !ok
};

/// What one who draws an area is told about it
struct AreaLook {
    int width = 0;  ///< In pixels of the interface, which are also the unit of the drawing
    int height = 0;
    XojFont font;  ///< Of the interface, its size in the same unit
    bool dark = false;
    bool highContrast = false;
    bool reducedMotion = false;
    std::string accent;  ///< Another accent color is another drawing: colors are resolved when it is drawn

    bool operator==(const AreaLook& o) const {
        return width == o.width && height == o.height && font.getName() == o.font.getName() &&
               font.getSize() == o.font.getSize() && dark == o.dark && highContrast == o.highContrast &&
               reducedMotion == o.reducedMotion && accent == o.accent;
    }
};

struct AreaDrawn {
    std::shared_ptr<const Drawing> drawing;  ///< nullptr: nothing to show
    std::string words;                       ///< What is to be seen, for somebody who cannot see it
    std::string error;                       ///< Not empty: it could not be drawn, and this is why
};

/// Knows the area only by its look and events. Tests draw and drive input with one in C++
class AreaPainter {
public:
    virtual ~AreaPainter() = default;
    /// Called in the main loop. @return nothing if it cannot be asked now: it is asked again soon
    virtual std::optional<AreaDrawn> draw(const AreaLook& look) const = 0;
    /// Whether the author gave a handler for this event
    virtual bool has(AreaHandler) const { return false; }
    /// Whether the owner is still alive (false once the plugin is disabled or panel removed)
    virtual bool isAlive() const { return true; }
    /// Whether a callback can run right now (no job, no pen on the page, not blocked, not already running)
    virtual bool isFree() const { return true; }
    /// Whether the application is currently blocked (an active drag is cancelled)
    virtual bool isBlocked() const { return false; }
    /// Creates the per-drag table `g`, held by the widget across `setContent`
    virtual std::shared_ptr<const void> makeDrag() const { return nullptr; }
    /// Calls press, move, release, cancel, hover or zoom. `look` supplies font and colors for overlays
    virtual AreaCallResult call(AreaHandler, const AreaEvent&, const std::shared_ptr<const void>&,
                                const AreaLook&) const {
        return {};
    }
    /// Reports an error from an input callback to the user (as for a tool)
    virtual void reportError(const std::string&) const {}
    /**
     * After draw() gave nothing: calls `fn` in the main loop when it may be asked again.
     * @return false if it cannot tell when that is
     */
    virtual bool whenFree(std::function<void()> fn) const { return false; }
    /// The bytes of the textures of all areas of one owner, which have one limit together
    virtual std::shared_ptr<std::atomic<size_t>> textureBytes() const = 0;
    /// Something which the author should know, for the log
    virtual void note(const std::string& message) const = 0;
};

}  // namespace xoj::blocks
