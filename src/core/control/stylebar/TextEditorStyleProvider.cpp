#include "TextEditorStyleProvider.h"

#include <functional>  // for hash

#include "control/ToolHandler.h"       // for ToolHandler
#include "control/tools/TextEditor.h"  // for TextEditor
#include "control/toolstyle/ToolUi.h"  // for ToolUi
#include "model/Text.h"                // for Text

namespace xoj::stylebar {

StyleBarState makeEditorState(const EditorContext& editor) {
    StyleBarState s;
    s.kind = ContextKind::TextEditor;
    s.targetKey = editor.editorKey == 0 ? 1 : editor.editorKey;
    s.count = 1;
    s.labelEditorOpen = editor.isLabel;
    s.isLinearLabel = editor.isLinearLabel;
    s.hasLabel = editor.isLabel;

    s.showFont = true;
    s.showFontFamily = true;
    s.showTextStyle = true;
    s.showTextColor = true;
    s.showTextHighlight = true;
    // The label of a linear shape is always centred
    s.showTextAlign = !editor.isLinearLabel;
    s.showTextJustify = !editor.isLinearLabel;

    const auto& f = editor.format;
    s.fontFamily = f.fontFamily;
    s.fontSize = f.fontSize;
    s.textBold = f.bold;
    s.textItalic = f.italic;
    s.textUnderline = f.underline;
    s.textStrikethrough = f.strikethrough;
    s.textSuperscript = f.superscript;
    s.textSubscript = f.subscript;
    s.textColor = f.color;
    s.textHighlight = f.highlight;
    s.canLink = true;
    s.link = f.link;
    s.lastTextHighlight = editor.lastHighlight;
    if (!editor.isLinearLabel) {
        s.textAlignment = f.alignment;
        s.textJustify = f.justify;
    }
    finalizeGroups(s);
    return s;
}

TextEditorStyleProvider::TextEditorStyleProvider(const StyleContext& context): context(context) {}

bool TextEditorStyleProvider::isActive() const { return context.ui.textEditor() != nullptr; }

StyleBarState TextEditorStyleProvider::state() const {
    const TextEditor* te = context.ui.textEditor();
    if (!te) {
        return StyleBarState{};
    }
    EditorContext ctx;
    ctx.format = te->getFormatState();
    ctx.lastHighlight = context.tools.getTextHighlightColor();
    ctx.isLabel = te->getLabelShape() != nullptr;
    ctx.isLinearLabel = te->isLinearLabel();
    ctx.editorKey = std::hash<const TextEditor*>{}(te);
    return makeEditorState(ctx);
}

void TextEditorStyleProvider::apply(const StyleEdit& edit) {
    TextEditor* te = context.ui.textEditor();
    if (!te) {
        return;
    }
    if (edit.font) {
        te->setFont(*edit.font);
    }
    if (edit.fontFamily) {
        te->setFontFamily(*edit.fontFamily);
    }
    if (edit.fontSize) {
        te->setFontSize(*edit.fontSize);
    }
    if (edit.fontSizeDelta) {
        te->adjustFontSize(*edit.fontSizeDelta);
    }
    if (edit.bold) {
        te->setBold(*edit.bold);
    }
    if (edit.italic) {
        te->setItalic(*edit.italic);
    }
    if (edit.underline) {
        te->setAttribute(Text::UNDERLINE, *edit.underline);
    }
    if (edit.strikethrough) {
        te->setAttribute(Text::STRIKETHROUGH, *edit.strikethrough);
    }
    // Enabling one script disables the other (Text::withAttribute): apply the disabling edit first
    if (edit.superscript && !*edit.superscript) {
        te->setAttribute(Text::SUPERSCRIPT, false);
    }
    if (edit.subscript && !*edit.subscript) {
        te->setAttribute(Text::SUBSCRIPT, false);
    }
    if (edit.superscript && *edit.superscript) {
        te->setAttribute(Text::SUPERSCRIPT, true);
    }
    if (edit.subscript && *edit.subscript) {
        te->setAttribute(Text::SUBSCRIPT, true);
    }
    if (edit.textColor) {
        Color c = *edit.textColor;
        c.alpha = 0xff;
        te->setColor(c);
    }
    if (edit.textHighlight) {
        if (*edit.textHighlight) {
            context.tools.setTextHighlightColor(**edit.textHighlight);
        }
        te->setHighlight(*edit.textHighlight);
    }
    if (!te->isLinearLabel()) {
        if (edit.textAlignment && edit.textJustify) {
            te->setAlignmentAndJustify(*edit.textAlignment, *edit.textJustify);
        } else if (edit.textAlignment) {
            te->setAlignment(*edit.textAlignment);
        } else if (edit.textJustify) {
            const auto cur = te->getFormatState();
            if (cur.justify != *edit.textJustify) {
                te->setJustify(*edit.textJustify);
            }
        }
    }
}

}  // namespace xoj::stylebar
