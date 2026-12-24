/*
 * Xournal++
 *
 * Undo action for a change of the paper color
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "model/PageRef.h"  // for PageRef
#include "util/Color.h"     // for Color

#include "UndoAction.h"  // for UndoAction

class Control;

class PageBackgroundColorUndoAction: public UndoAction {
public:
    PageBackgroundColorUndoAction(const PageRef& page, Color oldColor, Color newColor);

public:
    bool undo(Control* control) override;
    bool redo(Control* control) override;

    std::string getText() override;

    /// Gives the page the color and repaints it, if it is still in the document
    static bool apply(Control* control, const PageRef& page, Color color);

private:
    Color oldColor;
    Color newColor;
};
