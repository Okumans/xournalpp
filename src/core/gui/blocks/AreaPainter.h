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
#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <optional>    // for optional
#include <string>      // for string

#include "model/Font.h"  // for XojFont

class Drawing;

namespace xoj::blocks {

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

/// Knows the area only by its look. Tests draw with one in C++
class AreaPainter {
public:
    virtual ~AreaPainter() = default;
    /// Called in the main loop. @return nothing if it cannot be asked now: it is asked again soon
    virtual std::optional<AreaDrawn> draw(const AreaLook& look) const = 0;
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
