#include "TextInteraction.h"

#include "control/Control.h"           // for Control
#include "control/ToolHandler.h"       // for ToolHandler
#include "control/tools/TextEditor.h"  // for TextEditor
#include "gui/PageView.h"              // for XojPageView
#include "gui/XournalView.h"           // for XournalView
#include "model/Text.h"                // for Text
#include "view/LinkLook.h"             // for UnderlineLook
#include "view/LinkedWords.h"          // for linkedWordsOf

namespace xoj::interaction {

Hit TextInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    if (ctx.purpose == HitPurpose::Bind) {
        return hitTestBindTarget(e, x, y, ctx, /*wholeInterior=*/true);
    }
    return ElementInteraction::hitTest(e, x, y, ctx);
}

std::unique_ptr<xoj::view::LinkLook> TextInteraction::linkLook(const Element& e) const {
    const auto& text = static_cast<const Text&>(e);
    if (text.isInEditing()) {
        return nullptr;  // the editor draws the text, which is another one by now
    }
    return std::make_unique<xoj::view::UnderlineLook>(
            xoj::view::UnderlineLook::linesOf(text.getTransformation(), text.createFilledPangoLayout().get()));
}

std::vector<xoj::view::LinkedWords> TextInteraction::linkedWords(const Element& e) const {
    return xoj::view::linkedWordsOf(static_cast<const Text&>(e));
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
