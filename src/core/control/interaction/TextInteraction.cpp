#include "TextInteraction.h"

#include "control/Control.h"           // for Control
#include "control/ToolHandler.h"       // for ToolHandler
#include "control/canvastool/CanvasTool.h"  // for CanvasTool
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
    return std::make_unique<xoj::view::UnderlineLook>(
            xoj::view::UnderlineLook::linesOf(text.getTransformation(), text.createFilledPangoLayout().get()));
}

std::vector<xoj::view::LinkedWords> TextInteraction::linkedWords(const Element& e) const {
    return xoj::view::linkedWordsOf(static_cast<const Text&>(e));
}

bool TextInteraction::activate(const Element&, const ActivateContext& ctx) const {
    XojPageView& view = ctx.view;
    XournalView* xournal = view.getXournal();
    view.cancelPress();  // The second press of the double click may have started a box or a lasso
    xournal->clearSelection();
    ToolHandler* tools = xournal->getControl()->getToolHandler();
    if (!tools->activeCanvasTool().editsText()) {
        tools->selectTool(TOOL_TEXT);
        tools->fireToolChanged();
    }
    view.startText(ctx.x, ctx.y);
    view.getTextEditor()->selectAtCursor(TextEditor::SelectType::WORD);
    return true;
}

}  // namespace xoj::interaction
