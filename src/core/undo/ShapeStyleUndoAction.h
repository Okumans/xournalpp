/*
 * Xournal++
 *
 * Undo action for style changes of shapes (colour, size, line style, fill, corners, heads, opacity)
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>    // for unique_ptr
#include <optional>  // for optional
#include <string>    // for string
#include <vector>    // for vector

#include "control/stylebar/StyleBarModel.h"  // for ShapeLook
#include "model/PageRef.h"                   // for PageRef
#include "model/ShapeGeometry.h"             // for ShapeGeometry
#include "util/Range.h"                      // for Range

#include "UndoAction.h"  // for UndoAction

class Shape;
class Layer;
class Control;
class DocumentWrite;
class Text;

class ShapeStyleUndoAction: public UndoAction {
public:
    ShapeStyleUndoAction(const PageRef& page, Layer* layer);
    ShapeStyleUndoAction(ShapeStyleUndoAction const&) = delete;
    ShapeStyleUndoAction(ShapeStyleUndoAction&&) = delete;
    ShapeStyleUndoAction& operator=(ShapeStyleUndoAction const&) = delete;
    ShapeStyleUndoAction& operator=(ShapeStyleUndoAction&&) = delete;
    ~ShapeStyleUndoAction() override = default;

public:
    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;
    std::string getText() override;

    /// The label of a shape before and after an edit, with the frame each needs: a label size that does not fit grows
    /// the frame. nullptr = no label.
    struct LabelChange {
        std::unique_ptr<Text> before;
        ShapeGeometry beforeGeometry;
        std::unique_ptr<Text> after;
        ShapeGeometry afterGeometry;
    };

    /// The shape must already carry (or be about to carry) `after`; this action only swaps looks on undo/redo. With a
    /// label change, undo and redo put back the label and the geometry too, in the same step.
    void add(Shape* shape, xoj::stylebar::ShapeLook before, xoj::stylebar::ShapeLook after);
    void add(Shape* shape, xoj::stylebar::ShapeLook before, xoj::stylebar::ShapeLook after, LabelChange label);

    bool empty() const;

private:
    bool apply(bool useAfter);

    struct Entry {
        Shape* shape;
        xoj::stylebar::ShapeLook before;
        xoj::stylebar::ShapeLook after;
        std::optional<LabelChange> label;
    };
    std::vector<Entry> data;
    Layer* layer;
    Range changed;  ///< by the last takeBack() or repeat()
};
