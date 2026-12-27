#include "EraseHandler.h"

#include <memory>   // for make_unique, unique_ptr
#include <utility>  // for move
#include <vector>   // for vector

#include <gdk/gdk.h>  // for GdkRectangle
#include <glib.h>     // for gint

#include "control/ToolEnums.h"            // for ERASER_TYPE_DELETE_STROKE
#include "control/ToolHandler.h"          // for ToolHandler
#include "gui/LegacyRedrawable.h"         // for Redrawable
#include "model/Document.h"               // for Document
#include "model/DocumentWrite.h"          // for DocumentWrite
#include "model/Element.h"                // for Element, ELEMENT_STROKE
#include "model/Layer.h"                  // for Layer
#include "model/Shape.h"                  // for Shape
#include "model/Stroke.h"                 // for Stroke
#include "model/XojPage.h"                // for XojPage
#include "model/eraser/ErasableStroke.h"  // for ErasableStroke
#include "model/eraser/PaddedBox.h"       // for PaddedBox
#include "undo/UndoAction.h"              // for UndoAction
#include "undo/UndoRedoHandler.h"         // for UndoRedoHandler
#include "util/Range.h"                   // for Range
#include "util/SmallVector.h"             // for SmallVector
#include "util/i18n.h"                    // for _

EraseHandler::EraseHandler(UndoRedoHandler* undo, Document* doc, const PageRef& page, ToolHandler* handler,
                           LegacyRedrawable* view):
        page(page), handler(handler), view(view), doc(doc), undo(undo), recorder(*doc), halfEraserSize(0) {}

EraseHandler::~EraseHandler() {
    std::unique_ptr<UndoAction> pending = this->finalize();
    if (pending && this->undo) {
        this->undo->addUndoAction(std::move(pending));
    }
}

void EraseHandler::revert() {
    const bool cuts = !this->cut.empty();
    forgetCuts();
    this->recorder.rollback();
    this->removedWhole = false;
    if (cuts) {
        this->page->firePageChanged();  // the cut strokes are drawn whole again
    }
}

void EraseHandler::forgetCuts() {
    const DocumentWrite write(*this->doc);  // the workers may be drawing them
    for (auto& [layer, stroke]: this->cut) {
        delete stroke->getErasable();
        stroke->setErasable(nullptr);
    }
    this->cut.clear();
}

/**
 * Handle eraser event: "Delete Stroke" and "Standard", Whiteout is not handled here
 */
void EraseHandler::erase(double x, double y) {
    this->halfEraserSize = this->handler->getThickness();
    xoj::util::Rectangle<double> eraserRect(x - halfEraserSize, y - halfEraserSize, 2 * halfEraserSize,
                                            2 * halfEraserSize);

    Range rerenderRange;

    Layer* l = page->getSelectedLayer();

    SmallVector<Stroke*, 8> candidates;
    SmallVector<Shape*, 4> shapeCandidates;
    for (const auto& e: l->getElements()) {
        if (!e->getBoundingBox().intersects(eraserRect)) {
            continue;
        }
        if (e->getType() == ELEMENT_STROKE) {
            candidates.push_back(static_cast<Stroke*>(e.get()));
        } else if (e->getType() == ELEMENT_SHAPE) {
            shapeCandidates.push_back(static_cast<Shape*>(e.get()));
        }
    }
    Whole whole;
    for (Stroke* s: candidates) {
        eraseStroke(l, s, x, y, rerenderRange, whole);
    }
    for (Shape* s: shapeCandidates) {
        eraseShape(s, x, y, rerenderRange, whole);
    }
    if (!whole.empty()) {
        this->recorder.remove(this->page, *l, whole);
        this->removedWhole = true;
    }

    if (!rerenderRange.empty()) {
        this->view->rerenderRange(rerenderRange);
    }
}

void EraseHandler::eraseStroke(Layer* l, Stroke* s, double x, double y, Range& range, Whole& whole) {
    ErasableStroke* erasable = s->getErasable();
    if (!erasable) {
        if (this->handler->getEraserType() == ERASER_TYPE_DELETE_STROKE) {
            if (!s->intersects(x, y, halfEraserSize)) {
                // The stroke does not intersect the eraser square
                return;
            }

            whole.push_back(s);
            range = range.unite(Range(s->getBoundingBox()));
        } else {  // Default eraser
            const double paddingCoeff = PADDING_COEFFICIENT_CAP[s->getStrokeCapStyle()];
            const PaddedBox paddedEraserBox{{x, y}, halfEraserSize, halfEraserSize + paddingCoeff * s->getWidth()};
            auto intersectionParameters = s->intersectWithPaddedBox(paddedEraserBox);

            if (intersectionParameters.empty()) {
                // The stroke does not intersect the eraser square
                return;
            }

            {
                const DocumentWrite write(*doc);
                erasable = new ErasableStroke(*s);
                s->setErasable(erasable);
            }
            this->cut.emplace_back(l, s);
            erasable->beginErasure(intersectionParameters, range);
        }
    } else {
        /**
         * This stroke has already been touched by the eraser
         * (Necessarily the default eraser)
         */
        const double paddingCoeff = PADDING_COEFFICIENT_CAP[s->getStrokeCapStyle()];
        const PaddedBox paddedEraserBox{{x, y}, halfEraserSize, halfEraserSize + paddingCoeff * s->getWidth()};
        erasable->erase(paddedEraserBox, range);
    }
}

void EraseHandler::eraseShape(Shape* s, double x, double y, Range& range, Whole& whole) {
    // Whatever the eraser type, a shape is never cut: it is deleted whole, like ERASER_TYPE_DELETE_STROKE does
    if (s->distanceTo(x, y) > halfEraserSize) {
        return;
    }

    whole.push_back(s);
    range = range.unite(Range(s->getBoundingBox()));
}

std::unique_ptr<UndoAction> EraseHandler::finalize() {
    const bool cuts = !this->cut.empty();
    // The default eraser cut strokes and deleted whole elements in one gesture: undo redraws the page as a whole
    if (cuts && this->removedWhole) {
        this->recorder.changesWholePage(this->page);
    }
    while (!this->cut.empty()) {
        Layer* layer = this->cut.front().first;
        std::vector<EditRecorder::Replacement> replacements;
        for (const auto& [l, stroke]: this->cut) {
            if (l == layer) {
                EditRecorder::Replacement r{stroke, {}, EditRecorder::Identity::OTHER};
                for (auto& piece: stroke->getErasable()->getStrokes()) {
                    r.by.push_back(std::move(piece));
                }
                replacements.push_back(std::move(r));
            }
        }
        this->recorder.replace(this->page, *layer, std::move(replacements));

        const DocumentWrite write(*this->doc);  // the workers may be drawing them
        std::erase_if(this->cut, [layer](const auto& entry) {
            if (entry.first != layer) {
                return false;
            }
            delete entry.second->getErasable();
            entry.second->setErasable(nullptr);
            return true;
        });
    }
    this->removedWhole = false;
    if (cuts) {
        this->page->firePageChanged();
    }
    return this->recorder.finish(_("Erase stroke"));
}
