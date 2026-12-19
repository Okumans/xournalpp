#include "ShapeStyleController.h"

#include <utility>  // for move
#include <vector>   // for vector

#include "control/Control.h"              // for Control
#include "control/ShapeToolKind.h"        // for getShapeToolKindSpec
#include "control/ToolEnums.h"            // for TOOL_SHAPE
#include "control/ToolHandler.h"          // for ToolHandler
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

ShapeStyleController::State ShapeStyleController::state() const {
    State st;

    const std::vector<const Shape*> shapes = shapesOf(currentSelection(control));
    if (!shapes.empty()) {
        st.mode = RowMode::Selection;
        st.summary = summarize(shapes);
        return st;
    }

    ToolHandler* tools = control->getToolHandler();
    if (!tools || tools->getToolType() != TOOL_SHAPE) {
        return st;
    }

    // One synthetic look: the next shape the tool draws. Read from the ToolHandler, not from action state.
    st.mode = RowMode::Tool;
    const ShapeToolKindSpec& kind = getShapeToolKindSpec(tools->getShapeKind());
    const Tool& tool = tools->getTool(TOOL_SHAPE);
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
    switch (state().mode) {
        case RowMode::Selection:
            if (EditSelection* selection = currentSelection(control)) {
                selection->applyShapeStyleEdit(edit);
            }
            break;
        case RowMode::Tool:
            control->getToolHandler()->applyShapeStyleEdit(edit);
            break;
        case RowMode::Hidden:
            break;
    }
}

void ShapeStyleController::setStateListener(std::function<void()> cb) { listener = std::move(cb); }

void ShapeStyleController::notifyChanged() {
    if (listener) {
        listener();
    }
}

}  // namespace xoj::shapestyle
