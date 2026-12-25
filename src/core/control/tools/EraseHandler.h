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

#include <cstddef>  // for ptrdiff_t
#include <map>      // for map
#include <memory>   // for unique_ptr
#include <vector>  // for vector

#include "model/PageRef.h"  // for PageRef

class Control;
class DeleteUndoAction;
class Element;
class Document;
class EraseUndoAction;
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
     * Finalize any pending erase operations (requires caller to hold Document::lock() when
     * active EraseUndoAction entries exist) and return the finalized undo action for
     * registration with UndoRedoHandler AFTER releasing Document::lock().
     */
    std::unique_ptr<UndoAction> finalize();

    /// Takes back what the running gesture erased, leaving the undo stack alone
    void revert(Control* control);

private:
    void eraseStroke(Layer* l, Stroke* s, double x, double y, Range& range);
    void eraseShape(Layer* l, Shape* s, double x, double y, Range& range);
    /// Takes the element off the layer as a whole, and records it in eraseDeleteUndoAction
    void deleteWhole(Layer* l, Element* e, Range& range);

private:
    PageRef page;
    ToolHandler* handler;
    LegacyRedrawable* view;
    Document* doc;
    UndoRedoHandler* undo;

    std::unique_ptr<DeleteUndoAction> eraseDeleteUndoAction;
    std::unique_ptr<EraseUndoAction> eraseUndoAction;

    /// For each layer, the places (ascending, as before the gesture) of what deleteWhole() removed from it
    std::map<const Layer*, std::vector<std::ptrdiff_t>> deletedFrom;

    /// Layer and z-order of its elements when the current gesture began (see MixedEraseUndoAction)
    Layer* gestureLayer = nullptr;
    std::vector<const Element*> orderBefore;

    double halfEraserSize;

private:
    /**
     * Coefficient for adding padding to the erased sections of strokes.
     * It depends on the stroke cap style ROUND, BUTT or SQUARE.
     * The order must match the enum StrokeCapStyle in Stroke.h
     */
    static constexpr double PADDING_COEFFICIENT_CAP[] = {0.4, 0.01, 0.5};
};
