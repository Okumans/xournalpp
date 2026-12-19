#include "DrawDirModifiers.h"

#include <cmath>  // for abs

auto DrawDirModifiers::update(double width, double height, double lockRadius, bool flipShift, bool flipControl)
        -> Toggles {
    if (locked) {
        return {flipShift != lockedShift, flipControl != lockedControl, State::Locked};
    }
    const bool dirShift = width < 0;
    const bool dirControl = height < 0;
    if (std::abs(width) > lockRadius || std::abs(height) > lockRadius) {
        locked = true;
        lockedShift = dirShift;
        lockedControl = dirControl;
        return {flipShift != dirShift, flipControl != dirControl, State::JustLocked};
    }
    return {flipShift != dirShift, flipControl != dirControl, State::Following};
}
