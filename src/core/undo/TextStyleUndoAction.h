/*
 * Xournal++
 *
 * Undo action for formatting changes (font, colour, inline styles, alignment) of whole text boxes
 * of a selection: one step for all the boxes
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "model/Font.h"           // for XojFont
#include "model/PageRef.h"        // for PageRef
#include "model/Text.h"           // for Text::StyleRun
#include "model/TextAlignment.h"  // for TextAlignment
#include "util/Color.h"           // for Color
#include "util/Range.h"           // for Range

#include "UndoAction.h"  // for UndoAction

class Control;
class DocumentWrite;
class Layer;

class TextStyleUndoAction: public UndoAction {
public:
    /// Everything the formatting helpers of the selection can change in a text box
    struct Look {
        XojFont font;
        Color color;
        std::vector<Text::StyleRun> runs;
        TextAlignment align = TextAlignment::LEFT;
        bool justify = false;

        static Look of(const Text& text);
        void applyTo(Text& text) const;
    };

    TextStyleUndoAction(const PageRef& page, Layer* layer);
    ~TextStyleUndoAction() override = default;

    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;
    std::string getText() override;

    void add(Text* text, Look before, Look after);
    bool empty() const { return entries.empty(); }

private:
    struct Entry {
        Text* text;
        Look before;
        Look after;
    };
    bool apply(bool useAfter);

    std::vector<Entry> entries;
    Layer* layer;
    Range changed;  ///< by the last takeBack() or repeat()
};
