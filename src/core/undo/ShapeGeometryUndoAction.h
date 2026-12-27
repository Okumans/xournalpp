/*
 * Xournal++
 *
 * Undo action for a gesture that changes the geometry of live shapes (the ends of a line or arrow today; bend points
 * later): a before/after snapshot per shape, put back exactly.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "model/PageRef.h"        // for PageRef
#include "model/ShapeGeometry.h"  // for ShapeGeometry
#include "util/Range.h"           // for Range

#include "UndoAction.h"  // for UndoAction

class Control;
class DocumentWrite;
class Shape;

class ShapeGeometryUndoAction: public UndoAction {
public:
    /// `text` is what the undo menu shows
    ShapeGeometryUndoAction(const PageRef& page, std::string text);
    ShapeGeometryUndoAction(const ShapeGeometryUndoAction&) = delete;
    ShapeGeometryUndoAction& operator=(const ShapeGeometryUndoAction&) = delete;
    ~ShapeGeometryUndoAction() override = default;

    /// The shape must already carry `after`; this action only swaps geometries on undo and redo. The shape must outlive
    /// the action, as for every undo action holding elements.
    void add(Shape* s, ShapeGeometry before, ShapeGeometry after);
    bool empty() const;

    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;
    std::string getText() override;

private:
    bool apply(bool useAfter);

    struct Entry {
        Shape* shape;
        ShapeGeometry before;
        ShapeGeometry after;
    };
    std::vector<Entry> data;
    std::string text;
    Range changed;  ///< by the last takeBack() or repeat()
};
