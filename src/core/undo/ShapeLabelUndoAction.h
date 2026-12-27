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
#include "model/ShapeGeometry.h"  // for ShapeGeometry
#include "util/Range.h"           // for Range

#include "UndoAction.h"  // for UndoAction

class Control;
class DocumentWrite;
class Shape;
class Text;

class ShapeLabelUndoAction: public UndoAction {
public:
    /// `before` and `after` are copies owned by the action (nullptr = no label). The shape must already carry
    /// `after` and `afterGeometry`.
    ShapeLabelUndoAction(const PageRef& page, Shape* shape, std::unique_ptr<Text> before,
                         const ShapeGeometry& beforeGeometry, std::unique_ptr<Text> after,
                         const ShapeGeometry& afterGeometry);
    ShapeLabelUndoAction(const ShapeLabelUndoAction&) = delete;
    ShapeLabelUndoAction& operator=(const ShapeLabelUndoAction&) = delete;
    ~ShapeLabelUndoAction() override;

    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;
    std::string getText() override;

    /// Puts a label (nullptr = none) on the shape, then the exact geometry. Under the document lock.
    /// Setting the label may grow the frame: restoring the geometry afterwards puts back exactly what was there.
    static void put(Shape& shape, const Text* label, const ShapeGeometry& geometry);

private:
    bool apply(const Text* label, const ShapeGeometry& geometry);

    Shape* shape;
    std::unique_ptr<Text> before;
    ShapeGeometry beforeGeometry;
    std::unique_ptr<Text> after;
    ShapeGeometry afterGeometry;
    Range changed;  ///< by the last takeBack() or repeat()
};
