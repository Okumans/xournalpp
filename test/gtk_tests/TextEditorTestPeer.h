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
#include <string>    // for string
#include <utility>   // for pair

#include <gtk/gtk.h>

#include "control/tools/TextEditor.h"
#include "gui/FlyingClickableIcon.h"
#include "model/Font.h"
#include "util/Color.h"
#include "util/raii/GObjectSPtr.h"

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
    static int cursorOffset(const TextEditor* te) {
        GtkTextIter iter;
        gtk_text_buffer_get_iter_at_mark(te->buffer.get(), &iter, gtk_text_buffer_get_insert(te->buffer.get()));
        return gtk_text_iter_get_offset(&iter);
    }
    static void selectAll(TextEditor* te) { te->selectAtCursor(TextEditor::SelectType::ALL); }
    /// A click on the wrap handle which does not move it (nothing without a wrap handle)
    static bool clickWrapHandle(TextEditor* te);
    /// What an input method gets when it asks for the text around the cursor. The cursor is a byte offset in it.
    static std::pair<std::string, int> surroundingText(TextEditor* te) {
        xoj::util::GObjectSPtr<GtkIMContext> context(gtk_im_context_simple_new(), xoj::util::adopt);
        g_signal_connect(context.get(), "retrieve-surrounding", G_CALLBACK(TextEditor::iMRetrieveSurroundingCallback),
                         te);
        char* text = nullptr;
        int cursor = 0;
        int anchor = 0;
        if (!gtk_im_context_get_surrounding_with_selection(context.get(), &text, &cursor, &anchor)) {
            return {"", -1};
        }
        std::pair<std::string, int> result{text ? text : "", cursor};
        g_free(text);
        return result;
    }
    static void prepareHistory(TextEditor* te) { te->prepareTextEditHistory(); }
    static void recordHistory(TextEditor* te) { te->recordTextEditHistory(); }
    static std::string preedit(const TextEditor* te) { return te->preeditString ? te->preeditString.get() : ""; }
    static bool filterKey(TextEditor* te, guint keyval, GdkModifierType state = GdkModifierType(0), bool press = true) {
        te->setIMFocus(true);
        auto* root = gtk_widget_get_root(te->xournalWidget);
        GdkSurface* surface = root ? gtk_native_get_surface(GTK_NATIVE(root)) : nullptr;
        GdkDisplay* display = gtk_widget_get_display(te->xournalWidget);
        GdkSeat* seat = display ? gdk_display_get_default_seat(display) : nullptr;
        GdkDevice* keyboard = seat ? gdk_seat_get_keyboard(seat) : nullptr;
        GdkKeymapKey* keys = nullptr;
        int nKeys = 0;
        guint keycode = 0;
        int group = 0;
        if (display && gdk_display_map_keyval(display, keyval, &keys, &nKeys) && nKeys > 0) {
            keycode = keys[0].keycode;
            group = keys[0].group;
            g_free(keys);
        }
        const bool handled =
                gtk_im_context_filter_key(te->imContext.get(), press, surface, keyboard, 0, keycode, state, group);
        if (handled) {
            te->needImReset = true;
        }
        return handled;
    }
};

inline bool TextEditorTestPeer::clickWrapHandle(TextEditor* te) {
    if (!te->extendIcon) {
        return false;
    }
    bool clicked = false;
    GListModel* controllers = gtk_widget_observe_controllers(te->extendIcon->getWidget());
    for (guint i = 0; i < g_list_model_get_n_items(controllers); i++) {
        gpointer controller = g_list_model_get_item(controllers, i);
        if (GTK_IS_GESTURE_DRAG(controller)) {
            g_signal_emit_by_name(controller, "drag-begin", 0.0, 0.0);
            g_signal_emit_by_name(controller, "drag-end", 0.0, 0.0);
            clicked = true;
        }
        g_object_unref(controller);
    }
    g_object_unref(controllers);
    return clicked;
}
