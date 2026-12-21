#include "TextInteraction.h"

#include "control/Control.h"           // for Control
#include "control/ToolHandler.h"       // for ToolHandler
#include "control/tools/TextEditor.h"  // for TextEditor
#include "gui/PageView.h"              // for XojPageView
#include "gui/XournalView.h"           // for XournalView
#include "model/ShapeBinding.h"        // for bindTargetGeometry
#include "model/ShapeGeometry.h"       // for containsPoint, distanceToOutline

namespace xoj::interaction {

Hit TextInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    if (ctx.purpose == HitPurpose::Bind) {
        const auto geom = xoj::shape::bindTargetGeometry(e);
        if (!geom) {
            return Hit::none();
        }
        const xoj::util::Point<double> p(x, y);
        if (xoj::shape::containsPoint(geom->outline, p)) {
            return {HitKind::Outline, 0.0, false};
        }
        const double bindTol = BIND_SNAP_PX / (ctx.zoom > 0.0 ? ctx.zoom : 1.0);
        const double d = xoj::shape::distanceToOutline(geom->outline, p);
        return d < bindTol ? Hit{HitKind::Outline, d, false} : Hit::none();
    }
    return ElementInteraction::hitTest(e, x, y, ctx);
}

bool TextInteraction::activate(const Element&, const ActivateContext& ctx) const {
    XojPageView& view = ctx.view;
    XournalView* xournal = view.getXournal();
    const bool keepSmartSelect = ctx.tool == TOOL_SMART_SELECT;
    if (keepSmartSelect) {
        // The second press started a Smart Select gesture and may have put the object selection into move mode.
        // End that gesture before entering the text editor, but keep Smart Select as the active toolbar tool.
        view.cancelSmartSelect();
    }
    xournal->clearSelection();
    if (keepSmartSelect) {
        view.startText(ctx.x, ctx.y);
        // startText constructs an editor for an existing text object, whose initialization simulates a press.
        // This Smart Select double-click is not a text drag, so clear that synthetic press before hover motion
        // is delivered.
        if (TextEditor* editor = view.getTextEditor()) {
            editor->mouseReleased();
            editor->selectAtCursor(TextEditor::SelectType::WORD);
        }
    } else {
        ToolHandler* toolHandler = xournal->getControl()->getToolHandler();
        toolHandler->selectTool(TOOL_TEXT);
        toolHandler->fireToolChanged();
        // Simulate a button press; there's too many things that we could forget to do if we manually call
        // startText
        view.onButtonPressEvent(ctx.pos);
        if (TextEditor* editor = view.getTextEditor()) {
            editor->selectAtCursor(TextEditor::SelectType::WORD);
        }
    }
    return true;
}

}  // namespace xoj::interaction
