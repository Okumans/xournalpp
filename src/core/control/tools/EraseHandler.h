/*
 * Xournal++
 *
 * Handles the erase of stroke, in special split into different parts etc.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>   // for unique_ptr
#include <utility>  // for pair
#include <vector>   // for vector

#include "model/PageRef.h"      // for PageRef
#include "undo/EditRecorder.h"  // for EditRecorder

class Element;
class Document;
class Layer;
class Range;
class Shape;
class LegacyRedrawable;
class Stroke;
class ToolHandler;
class UndoAction;
class UndoRedoHandler;

class EraseHandler {
public:
    EraseHandler(UndoRedoHandler* undo, Document* doc, const PageRef& page, ToolHandler* handler,
                 LegacyRedrawable* view);
    virtual ~EraseHandler();

public:
    void erase(double x, double y);
    /**
     * Ends the gesture: replaces the cut strokes with what is left of them and returns the undo step, nullptr if the
     * gesture changed nothing. The caller must not hold the document lock.
     */
    std::unique_ptr<UndoAction> finalize();

    /// Takes back what the running gesture erased, leaving the undo stack alone
    void revert();

private:
    /// Elements to take off the layer as a whole
    using Whole = std::vector<const Element*>;

    void eraseStroke(Layer* l, Stroke* s, double x, double y, Range& range, Whole& whole);
    void eraseShape(Shape* s, double x, double y, Range& range, Whole& whole);
    /// Ends the erasure of the cut strokes, which stay on their layer as they were
    void forgetCuts();

private:
    PageRef page;
    ToolHandler* handler;
    LegacyRedrawable* view;
    Document* doc;
    UndoRedoHandler* undo;

    /// The strokes the default eraser has touched: still on their layer until the gesture ends
    std::vector<std::pair<Layer*, Stroke*>> cut;
    EditRecorder recorder;
    /// Whether some element was taken off as a whole
    bool removedWhole = false;

    double halfEraserSize;

private:
    /**
     * Coefficient for adding padding to the erased sections of strokes.
     * It depends on the stroke cap style ROUND, BUTT or SQUARE.
     * The order must match the enum StrokeCapStyle in Stroke.h
     */
    static constexpr double PADDING_COEFFICIENT_CAP[] = {0.4, 0.01, 0.5};
};
