/*
 * Xournal++
 *
 * Style bar context of an open text editor (a text box or the label of a shape). Highest priority.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "control/stylebar/StyleBarModel.h"     // for StyleBarState, StyleEdit
#include "control/stylebar/StyleBarProvider.h"  // for StyleBarProvider
#include "control/stylebar/StyleContext.h"      // for StyleContext
#include "control/tools/TextEditor.h"           // for TextEditor::FormatState


namespace xoj::stylebar {

/// What the provider reads from the editor
struct EditorContext {
    TextEditor::FormatState format;
    /// The highlight used last
    Color lastHighlight = xoj::highlight::defaultTextColor();
    /// The editor is on the label of a shape
    bool isLabel = false;
    /// The label of a linear shape (always centred)
    bool isLinearLabel = false;
    /// Identifies the editor
    size_t editorKey = 1;
};

/// The state of the bar for an editor. Pure: no access to the application.
StyleBarState makeEditorState(const EditorContext& editor);

class TextEditorStyleProvider: public StyleBarProvider {
public:
    explicit TextEditorStyleProvider(const StyleContext& context);

    /// Whenever Control::getTextEditor() is not null
    bool isActive() const override;
    StyleBarState state() const override;
    /// Applies to the editor itself (the editor's own undo history stays intact). The alignment is dropped for the
    /// label of a linear shape.
    void apply(const StyleEdit& edit) override;

private:
    StyleContext context;
};

}  // namespace xoj::stylebar
