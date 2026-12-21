/*
 * Xournal++
 *
 * Undo action that restores only ShapeBinding values (never points), so it composes safely with
 * MoveUndoAction, ScaleUndoAction, and RotateUndoAction inside GroupUndoAction.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>   // for array
#include <string>  // for string
#include <vector>  // for vector

#include "model/PageRef.h"     // for PageRef
#include "model/ShapeTypes.h"  // for ShapeBinding

#include "UndoAction.h"  // for UndoAction

class Control;
class Shape;

class ShapeBindingUndoAction: public UndoAction {
public:
    ShapeBindingUndoAction(const PageRef& page, std::string text);
    ShapeBindingUndoAction(const ShapeBindingUndoAction&) = delete;
    ShapeBindingUndoAction& operator=(const ShapeBindingUndoAction&) = delete;
    ~ShapeBindingUndoAction() override = default;

    /// `s` must already carry `after`; this action only restores bindings on undo and redo (never mutating points).
    void add(Shape* s, std::array<ShapeBinding, 2> before, std::array<ShapeBinding, 2> after);
    bool empty() const;

    bool undo(Control* control) override;
    bool redo(Control* control) override;
    std::string getText() override;

private:
    bool apply(Control* control, bool useAfter);

    struct Entry {
        Shape* shape = nullptr;
        std::array<ShapeBinding, 2> before{};
        std::array<ShapeBinding, 2> after{};
    };
    std::vector<Entry> data;
    std::string text;
};
