#include "ShapeStyleController.h"

#include <utility>  // for move
#include <vector>   // for vector

#include "control/Control.h"              // for Control
#include "control/ShapeToolKind.h"        // for getShapeToolKindSpec
#include "control/ToolEnums.h"            // for TOOL_SHAPE
#include "control/ToolHandler.h"          // for ToolHandler
#include "control/UndoRedoController.h"   // for UndoRedoController
#include "control/tools/EditSelection.h"  // for EditSelection
#include "gui/MainWindow.h"               // for MainWindow
#include "gui/XournalView.h"              // for XournalView
#include "model/Element.h"                // for Element, ELEMENT_SHAPE
#include "model/Shape.h"                  // for Shape

namespace xoj::shapestyle {

ShapeStyleController::ShapeStyleController(Control* control): control(control) {}

/// The selection of the main window, if there is a window and a selection
static EditSelection* currentSelection(Control* control) {
    MainWindow* win = control->getWindow();
    XournalView* view = win ? win->getXournal() : nullptr;
    return view ? view->getSelection() : nullptr;
}

static std::vector<const Shape*> shapesOf(const EditSelection* selection) {
    std::vector<const Shape*> shapes;
    if (selection) {
        for (const Element* e: selection->getElementsView()) {
            if (e->getType() == ELEMENT_SHAPE) {
                shapes.push_back(static_cast<const Shape*>(e));
            }
        }
    }
    return shapes;
}

RowMode ShapeStyleController::mode() const {
    const EditSelection* selection = currentSelection(control);
    if (selection) {
        for (const Element* e: selection->getElementsView()) {
            if (e->getType() == ELEMENT_SHAPE) {
                return RowMode::Selection;
            }
        }
    }
    ToolHandler* tools = control->getToolHandler();
    return tools && tools->getToolType() == TOOL_SHAPE ? RowMode::Tool : RowMode::Hidden;
}

ShapeStyleController::State ShapeStyleController::state() const {
    State st;
    st.mode = mode();
    if (st.mode == RowMode::Selection) {
        st.summary = summarize(shapesOf(currentSelection(control)));
        return st;
    }
    if (st.mode == RowMode::Hidden) {
        return st;
    }

    // One synthetic look: the next shape the tool draws. Read from the ToolHandler, not from action state.
    ToolHandler* tools = control->getToolHandler();
    const ShapeToolKindSpec& kind = getShapeToolKindSpec(tools->getShapeKind());
    const Tool& tool = tools->shapeTool();
    const ShapeStyle style = tools->currentShapeStyle();

    ShapeStyleSummary& s = st.summary;
    s.count = 1;
    s.allClosed = isClosedKind(kind.shape);
    s.allCornered = kind.shape == ShapeKind::Rectangle || kind.shape == ShapeKind::Diamond;
    // Only the arrow kinds have a head to choose: a plain Line hides the Heads group
    s.allLinear = kind.start != ArrowHead::None || kind.end != ArrowHead::None;
    s.color = tool.getColor();
    s.color->alpha = 0xff;
    s.fill = style.fill;
    s.width = style.width;
    s.lineStyle = style.lineStyle;
    s.corners = style.corners;
    s.startHead = style.startHead;
    s.endHead = style.endHead;
    s.opacity = style.opacity;
    st.toolHeadStyle = tools->getShapeHeadStyle();
    return st;
}

void ShapeStyleController::apply(const ShapeStyleEdit& edit) {
    switch (mode()) {
        case RowMode::Selection: {
            EditSelection* selection = currentSelection(control);
            if (!selection) {
                break;
            }
            // Adding the undo action and rebuilding the selection notify: send one notification at the end
            holdNotifications = true;
            if (selection->applyShapeStyleEdit(edit)) {
                // The shapes may have grown (width, heads): rebuild the selection so its frame contains them
                UndoRedoController::reselect(control);
            }
            holdNotifications = false;
            notifyChanged();
            break;
        }
        case RowMode::Tool:
            control->getToolHandler()->applyShapeStyleEdit(edit);
            break;
        case RowMode::Hidden:
            break;
    }
}

void ShapeStyleController::setStateListener(std::function<void()> cb) { listener = std::move(cb); }

void ShapeStyleController::notifyChanged() {
    if (holdNotifications || !listener || inListener) {
        return;
    }
    inListener = true;
    listener();
    inListener = false;
}

}  // namespace xoj::shapestyle
