/*
 * Xournal++
 *
 * Undo action for editing the label of a live shape: puts back the label together with the frame (a label that
 * did not fit made the box grow)
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr
#include <string>  // for string

#include "model/PageRef.h"        // for PageRef
#include "model/ShapeGeometry.h"  // for Frame

#include "UndoAction.h"  // for UndoAction

class Control;
class Layer;
class Shape;
class Text;

class ShapeLabelUndoAction: public UndoAction {
public:
    /// The geometry a label edit can change: the frame and the height it has without the growth a label forces
    struct Geometry {
        xoj::shape::Frame frame;
        double unfittedHeight;
    };

    /// `before` and `after` are copies owned by the action (nullptr = no label). The shape must already carry
    /// `after` and `afterGeometry`.
    ShapeLabelUndoAction(const PageRef& page, Layer* layer, Shape* shape, std::unique_ptr<Text> before,
                         const Geometry& beforeGeometry, std::unique_ptr<Text> after, const Geometry& afterGeometry);
    ShapeLabelUndoAction(const ShapeLabelUndoAction&) = delete;
    ShapeLabelUndoAction& operator=(const ShapeLabelUndoAction&) = delete;
    ~ShapeLabelUndoAction() override;

    bool undo(Control* control) override;
    bool redo(Control* control) override;
    std::string getText() override;

    /// Reads the frame and unfitted height of a closed shape (a linear shape has no frame: both stay default)
    static Geometry geometryOf(const Shape& shape);

private:
    bool apply(Control* control, const Text* label, const Geometry& geometry, bool undone);

    Layer* layer;
    Shape* shape;
    std::unique_ptr<Text> before;
    Geometry beforeGeometry;
    std::unique_ptr<Text> after;
    Geometry afterGeometry;
};
