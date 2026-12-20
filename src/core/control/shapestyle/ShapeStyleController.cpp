#include "ShapeStyleController.h"

#include <algorithm>   // for clamp
#include <cstddef>     // for size_t
#include <cstdint>     // for uint8_t, uint64_t
#include <functional>  // for hash
#include <utility>     // for move
#include <vector>      // for vector

#include "control/Control.h"              // for Control
#include "control/ShapeToolKind.h"        // for getShapeToolKindSpec
#include "control/ToolEnums.h"            // for TOOL_SHAPE
#include "control/ToolHandler.h"          // for ToolHandler
#include "control/UndoRedoController.h"   // for UndoRedoController
#include "control/tools/EditSelection.h"  // for EditSelection
#include "control/tools/TextEditor.h"     // for TextEditor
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

/**
 * A shape label is being edited. The row then leaves the label alone: the Text group is hidden and its edits are
 * dropped. The editor owns a copy of the label and writes it back, in one undo step, when it ends: a change made to the
 * shape in the meantime would be overwritten, and the editor's own history and layout would not know about it. (Opening
 * the editor clears the selection, so the row is not even shown then: this is the guard for any other way in.)
 */
static bool labelEditorOpen(Control* control) {
    const TextEditor* editor = control->getTextEditor();
    return editor && editor->getLabelShape() != nullptr;
}

/// Order-independent: rebuilding the selection around the same elements gives the same key
static size_t targetKeyOf(const EditSelection* selection) {
    size_t key = 0;
    if (selection) {
        for (const Element* e: selection->getElementsView()) {
            // Mix each pointer hash so that sums of nearby addresses do not collide easily
            uint64_t h = std::hash<const Element*>{}(e);
            h ^= h >> 33;
            h *= 0xff51afd7ed558ccdULL;
            h ^= h >> 33;
            key += static_cast<size_t>(h);
        }
    }
    return key == 0 ? 1 : key;
}

namespace {
/// Sets a flag for a scope and restores its previous value, whatever leaves the scope
class FlagScope {
public:
    explicit FlagScope(bool& flag): flag(flag), previous(flag) { flag = true; }
    ~FlagScope() { flag = previous; }
    FlagScope(const FlagScope&) = delete;
    FlagScope& operator=(const FlagScope&) = delete;

private:
    bool& flag;
    bool previous;
};
}  // namespace

RowMode ShapeStyleController::mode() const {
    const EditSelection* selection = currentSelection(control);
    if (selection) {
        for (const Element* e: selection->getElementsView()) {
            if (e->getType() == ELEMENT_SHAPE) {
                return RowMode::Selection;
            }
        }
    }
    // The tool selected in the toolbar, not the active one: a middle-drag pan, the stylus eraser tip or a drag in the
    // margin switch the active tool for the length of a gesture, and the row must stay where it is
    ToolHandler* tools = control->getToolHandler();
    return tools && tools->getToolbarToolType() == TOOL_SHAPE ? RowMode::Tool : RowMode::Hidden;
}

ShapeStyleController::State ShapeStyleController::state() const {
    State st;
    st.mode = mode();
    if (st.mode == RowMode::Hidden) {
        return st;
    }
    ToolHandler* tools = control->getToolHandler();
    if (const Tool& shapes = tools->getTool(TOOL_SHAPE); shapes.hasCapability(TOOL_CAP_SIZE)) {
        for (int i = 0; i < Tool::toolSizes; ++i) {
            st.widthPresets[static_cast<size_t>(i)] = shapes.getThickness(static_cast<ToolSize>(i));
        }
    }
    if (st.mode == RowMode::Selection) {
        const EditSelection* selection = currentSelection(control);
        st.summary = summarize(shapesOf(selection));
        if (labelEditorOpen(control)) {
            st.summary.hasLabel = false;
        }
        st.targetKey = targetKeyOf(selection);
        return st;
    }

    // One synthetic look: the next shape the toolbar's Shape tool draws. Read from the ToolHandler, not from action
    // state.
    const Tool& tool = tools->getTool(TOOL_SHAPE);
    const ShapeToolKindSpec& kind = getShapeToolKindSpec(tools->getToolbarShapeKind());
    const ShapeStyle style = tools->toolbarShapeStyle();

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
    st.toolHeadStyle = tools->getToolbarShapeHeadStyle();
    st.toolFillAlpha = static_cast<uint8_t>(std::clamp(tool.getFillAlpha(), 0, 255));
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
            ShapeStyleEdit allowed = edit;
            if (labelEditorOpen(control)) {
                allowed.labelSize.reset();
                allowed.labelAlignment.reset();
                allowed.labelColor.reset();
            }
            {
                FlagScope hold(holdNotifications);
                if (selection->applyShapeStyleEdit(allowed)) {
                    // The shapes may have grown (width, heads): rebuild the selection so its frame contains them
                    UndoRedoController::reselect(control);
                }
            }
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
    if (holdNotifications || !listener) {
        return;
    }
    if (inListener) {
        pendingNotification = true;
        return;
    }
    {
        FlagScope running(inListener);
        pendingNotification = false;
        listener();
    }
    if (pendingNotification) {
        // The listener changed something the state depends on: tell it once more, without looping
        FlagScope running(inListener);
        pendingNotification = false;
        listener();
        pendingNotification = false;
    }
}

}  // namespace xoj::shapestyle
