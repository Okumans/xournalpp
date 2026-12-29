/*
 * Xournal++
 *
 * The window as the tool and style commands see it: the actions, what shows the tool, and the canvas
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include <gio/gio.h>  // for GCancellable

#include "control/align/AlignOffer.h"  // for AlignCommand, AlignOffer
#include "enums/Action.enum.h"      // for Action
#include "model/PageRef.h"          // for PageRef
#include "util/Color.h"             // for Color
#include "util/GVariantTemplate.h"  // for makeGVariant
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

class EditSelection;
class Element;
class Layer;
class TextEditor;

namespace xoj::stylebar {
enum class OrderChange;
}

namespace xoj::canvastool {
class CanvasTool;
}

/// The window implements it. A test replaces it, so that the commands run without a window.
class ToolUi {
public:
    virtual ~ToolUi() = default;

    /// Whether the window is there yet. Ask before setting an action during startup
    virtual bool hasActions() const = 0;
    template <class T>
    void setActionState(Action action, T state) {
        setActionVariant(action, makeGVariant(state));
    }
    /// @param state a floating reference, which is taken over
    virtual void setActionVariant(Action action, GVariant* state) = 0;
    virtual void setActionEnabled(Action action, bool enabled) = 0;

    /// The tool, size or drawing mode shown in the status line may have changed
    virtual void updateToolStatus() = 0;
    /// Something a style bar shows may have changed
    virtual void updateStyleBars() = 0;
    virtual void updateCursor() = 0;

    virtual bool hasCanvas() const = 0;
    /// nullptr without a selection, or without a canvas
    virtual EditSelection* selection() const = 0;
    /// nullptr if no text is edited
    virtual TextEditor* textEditor() const = 0;

    // Without a canvas, the following do nothing

    virtual void clearSelection() = 0;
    virtual void clearSelectionEndText() = 0;
    /// Selects this element of the layer, if the page is shown
    virtual void selectElement(const PageRef& page, Layer* layer, Element* element) = 0;
    /// The gesture running on the canvas is dropped
    virtual void cancelToolInput() = 0;
    /// Cancel and drop what a tool which is going away has going on on the canvas, leaving nothing behind
    virtual void dropGesturesOf(const xoj::canvastool::CanvasTool& tool) = 0;
    virtual void endTextAllPages() = 0;
    virtual void endLinkAllPages() = 0;
    virtual void endSplineAllPages() = 0;
    virtual void resetShapeRecognizers() = 0;
    /// One undo step
    virtual void reorderSelection(xoj::stylebar::OrderChange change) = 0;
    /// What can be aligned of the selection. Cheap: it is known since the selection changed
    virtual xoj::align::AlignOffer alignOffer() const = 0;
    /// One undo step at most. Nothing happens if the command cannot be used now
    virtual void align(const xoj::align::AlignCommand& command) = 0;
    /// The elements of the selection have grown: its frame goes around them again
    virtual void reselect() = 0;
    /// Gives these elements, which have to be made anew for it (formulas), this color. Unless cancelled
    virtual void recolorLater(const PageRef& page, std::vector<const Element*> elements, Color color,
                              xoj::util::GObjectSPtr<GCancellable> cancellable) = 0;

    virtual void showError(const std::string& message) = 0;
};
