/*
 * Xournal++
 *
 * Undo action for style changes of shapes (size, line style, fill)
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "model/PageRef.h"     // for PageRef
#include "model/ShapeTypes.h"  // for ShapeStyle

#include "UndoAction.h"  // for UndoAction

class Shape;
class Layer;
class Control;

class ShapeStyleUndoAction: public UndoAction {
public:
    ShapeStyleUndoAction(const PageRef& page, Layer* layer);
    ShapeStyleUndoAction(ShapeStyleUndoAction const&) = delete;
    ShapeStyleUndoAction(ShapeStyleUndoAction&&) = delete;
    ShapeStyleUndoAction& operator=(ShapeStyleUndoAction const&) = delete;
    ShapeStyleUndoAction& operator=(ShapeStyleUndoAction&&) = delete;
    ~ShapeStyleUndoAction() override = default;

public:
    bool undo(Control* control) override;
    bool redo(Control* control) override;
    std::string getText() override;

    /// The shape must already carry (or be about to carry) `after`; this action only swaps styles on undo/redo
    void add(Shape* shape, ShapeStyle before, ShapeStyle after);

    bool empty() const;

private:
    bool apply(Control* control, bool useAfter);

    struct Entry {
        Shape* shape;
        ShapeStyle before;
        ShapeStyle after;
    };
    std::vector<Entry> data;
    Layer* layer;
};
