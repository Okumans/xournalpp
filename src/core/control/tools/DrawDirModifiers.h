/*
 * Xournal++
 *
 * Drawing direction modifiers for shape tools
 *
 * @license GNU GPLv2 or later
 */

#pragma once

/**
 * @brief "Drawing direction modifiers" (Settings::getDrawDirModsEnabled): dragging to the left toggles Shift, dragging
 * up toggles Control. The toggles follow the drag until it leaves a radius around the press point, then lock.
 */
class DrawDirModifiers {
public:
    enum class State { Following, JustLocked, Locked };
    struct Toggles {
        bool shift = false;
        bool control = false;
        State state = State::Following;
    };

    /**
     * @param width, height The drag vector (current point - press point)
     * @param lockRadius Distance from the press point beyond which the toggles lock
     * @param flipShift, flipControl Toggles applied regardless of the direction
     * @return Whether Shift and Control are toggled by the drag direction
     */
    Toggles update(double width, double height, double lockRadius, bool flipShift = false, bool flipControl = false);

private:
    bool locked = false;
    bool lockedShift = false;
    bool lockedControl = false;
};
