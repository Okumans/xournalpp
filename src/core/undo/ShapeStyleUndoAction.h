/*
 * Xournal++
 *
 * Undo action for style changes of shapes (colour, size, line style, fill, corners, heads, opacity)
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "control/shapestyle/ShapeStyleModel.h"  // for ShapeLook
#include "model/PageRef.h"                       // for PageRef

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

    /// The shape must already carry (or be about to carry) `after`; this action only swaps looks on undo/redo
    void add(Shape* shape, xoj::shapestyle::ShapeLook before, xoj::shapestyle::ShapeLook after);

    bool empty() const;

private:
    bool apply(Control* control, bool useAfter);

    struct Entry {
        Shape* shape;
        xoj::shapestyle::ShapeLook before;
        xoj::shapestyle::ShapeLook after;
    };
    std::vector<Entry> data;
    Layer* layer;
};
