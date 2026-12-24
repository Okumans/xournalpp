/*
 * Xournal++
 *
 * Test access to the private parts of TextEditor (it declares this struct a friend). Shared by the GTK tests so
 * there is a single definition in the test binary.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <optional>  // for optional

#include <gtk/gtk.h>

#include "control/tools/TextEditor.h"
#include "model/Font.h"
#include "util/Color.h"

struct TextEditorTestPeer {
    static void commitString(TextEditor* te, const char* str) {
        TextEditor::iMCommitCallback(te->imContext.get(), str, te);
    }
    static void insertPasted(TextEditor* te, const char* str) { te->insertPastedText(str); }
    static void moveCursorToEnd(TextEditor* te) {
        GtkTextIter endIter;
        gtk_text_buffer_get_end_iter(te->buffer.get(), &endIter);
        te->moveCursorIterator(&endIter, false);
    }
    static void placeCursor(TextEditor* te, int offset) {
        GtkTextIter iter;
        gtk_text_buffer_get_iter_at_offset(te->buffer.get(), &iter, offset);
        te->moveCursorIterator(&iter, false);
    }
    static void backspace(TextEditor* te) { te->backspace(); }
    static void invalidateLayout(TextEditor* te) {
        te->layoutStatus = TextEditor::LayoutStatus::NEEDS_ATTRIBUTES_UPDATE;
    }
    static void jumpLines(TextEditor* te, GtkTextIter* iter, int count) { te->jumpALine(iter, count); }
    static GtkTextBuffer* buffer(const TextEditor* te) { return te->buffer.get(); }
    static const std::optional<XojFont>& typingFont(const TextEditor* te) { return te->typing.font; }
    static const std::optional<Color>& typingColor(const TextEditor* te) { return te->typing.color; }
    static size_t historySize(const TextEditor* te) { return te->textEditHistory.size(); }
    static void prepareHistory(TextEditor* te) { te->prepareTextEditHistory(); }
    static void recordHistory(TextEditor* te) { te->recordTextEditHistory(); }
};
