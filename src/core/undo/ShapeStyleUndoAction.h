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

#include "control/shapestyle/ShapeStyleModel.h"  // for ShapeLook
#include "model/PageRef.h"                       // for PageRef

#include "ShapeLabelUndoAction.h"  // for ShapeLabelUndoAction::Geometry
#include "UndoAction.h"            // for UndoAction

class Shape;
class Layer;
class Control;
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
    bool undo(Control* control) override;
    bool redo(Control* control) override;
    std::string getText() override;

    /// The label of a shape before and after an edit, with the frame each needs: a label size that does not fit grows
    /// the frame. nullptr = no label.
    struct LabelChange {
        std::unique_ptr<Text> before;
        ShapeLabelUndoAction::Geometry beforeGeometry;
        std::unique_ptr<Text> after;
        ShapeLabelUndoAction::Geometry afterGeometry;
    };

    /// The shape must already carry (or be about to carry) `after`; this action only swaps looks on undo/redo. With a
    /// label change, undo and redo put back the label, the frame and the unfitted height too, in the same step.
    void add(Shape* shape, xoj::shapestyle::ShapeLook before, xoj::shapestyle::ShapeLook after);
    void add(Shape* shape, xoj::shapestyle::ShapeLook before, xoj::shapestyle::ShapeLook after, LabelChange label);

    bool empty() const;

private:
    bool apply(Control* control, bool useAfter);

    struct Entry {
        Shape* shape;
        xoj::shapestyle::ShapeLook before;
        xoj::shapestyle::ShapeLook after;
        std::optional<LabelChange> label;
    };
    std::vector<Entry> data;
    Layer* layer;
};
