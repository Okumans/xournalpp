/*
 * Xournal++
 *
 * Key bindings for text editor event handling
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>
#include <initializer_list>
#include <unordered_map>
#include <vector>

#include <gdk/gdk.h>
#include <gdk/gdkevents.h>
#include <gdk/gdkkeysyms.h>

#include "gui/inputdevices/InputEvents.h"
#include "util/Assert.h"
#include "util/i18n.h"

#include "TextEditor.h"

struct PressedModifier {
    constexpr explicit PressedModifier(GdkModifierType mod): mod(mod) {}
    constexpr PressedModifier operator&(PressedModifier o) const {
        return PressedModifier((GdkModifierType)(mod | o.mod));
    }

    GdkModifierType mod;
};
constexpr PressedModifier NONE{(GdkModifierType)0};
constexpr PressedModifier CTRL(GDK_CONTROL_MASK);
constexpr PressedModifier SHIFT(GDK_SHIFT_MASK);

struct TextEditor::KeyBindings {
    using hash_type = uint64_t;
    using keyval_type = std::invoke_result_t<decltype(gdk_key_event_get_keyval), GdkEvent*>;
    static_assert(std::is_same<keyval_type, guint>::value);
    using mapped_type = bool (*)(TextEditor*);
    using value_type = std::pair<const hash_type, mapped_type>;
    static_assert(sizeof(PressedModifier) + sizeof(keyval_type) == sizeof(hash_type));

    /// A command listed in the shortcut sheet: what it is called there and every key that runs it
    struct Command {
        TextEditor::Command id;
        const char* label;        ///< Key cap text of the key shown; the other keys are unlisted aliases
        const char* description;  ///< N_()
        std::vector<hash_type> keys;
        mapped_type run;
    };
    static const std::vector<Command>& commands();

    /// `unlisted` are the keys of no listed command (cursor movement, clipboard, ...)
    KeyBindings(std::initializer_list<value_type> unlisted): table(unlisted) {
        for (const Command& command: commands()) {
            for (hash_type key: command.keys) {
                [[maybe_unused]] const bool added = table.emplace(key, command.run).second;
                xoj_assert(added);
            }
        }
    }

    static constexpr hash_type hash(PressedModifier mod, keyval_type keyval) {
        return (static_cast<hash_type>(keyval) | (static_cast<hash_type>(mod.mod) << 32));
    }

    static hash_type hash(const KeyEvent& e) { return hash(PressedModifier(e.state), e.keyval); }
    std::unordered_map<hash_type, mapped_type> table;

    bool processEvent(TextEditor* te, const KeyEvent& e) const {
        // GTK takes the Shift key as used up by an uppercase letter, but that could come from Caps Lock as well
        if (gdk_keyval_is_upper(e.keyval) && !gdk_keyval_is_lower(e.keyval) && e.sourceEvent &&
            (gdk_event_get_modifier_state(e.sourceEvent) & GDK_SHIFT_MASK)) {
            if (const auto it = table.find(hash(PressedModifier(e.state) & SHIFT, e.keyval)); it != table.end()) {
                return it->second(te);
            }
        }
        const auto it = table.find(hash(e));
        return it != table.end() && it->second(te);
    }

    static bool undo(TextEditor* te) { return te->undoTextEdit(); }
    static bool redo(TextEditor* te) { return te->redoTextEdit(); }
};

template <auto fun, auto... a>
bool wrap(TextEditor* te) {
    (te->*fun)(a...);
    return true;
}

#define move_binding(mod, key, mvt, dir)                                                                    \
    {KeyBindings::hash(mod, GDK_KEY_##key), wrap<&TextEditor::moveCursor, mvt, dir, false>},                \
            {KeyBindings::hash(mod & SHIFT, GDK_KEY_##key), wrap<&TextEditor::moveCursor, mvt, dir, true>}, \
            {KeyBindings::hash(mod, GDK_KEY_KP_##key), wrap<&TextEditor::moveCursor, mvt, dir, false>}, {   \
        KeyBindings::hash(mod& SHIFT, GDK_KEY_KP_##key), wrap<&TextEditor::moveCursor, mvt, dir, true>      \
    }

inline const std::vector<TextEditor::KeyBindings::Command>& TextEditor::KeyBindings::commands() {
    using Id = TextEditor::Command;
    static const std::vector<Command> list = {
            {Id::BOLD,
             "Ctrl+B",
             N_("Bold"),
             {hash(CTRL, GDK_KEY_b), hash(CTRL, GDK_KEY_B)},
             wrap<&TextEditor::toggleBoldFace>},
            {Id::ITALIC,
             "Ctrl+I",
             N_("Italic"),
             {hash(CTRL, GDK_KEY_i), hash(CTRL, GDK_KEY_I)},
             wrap<&TextEditor::toggleItalicFace>},
            {Id::UNDERLINE,
             "Ctrl+U",
             N_("Underline"),
             {hash(CTRL, GDK_KEY_u), hash(CTRL, GDK_KEY_U)},
             wrap<&TextEditor::toggleAttribute<Text::UNDERLINE>>},
            {Id::STRIKETHROUGH,
             "Ctrl+Shift+X",
             N_("Strikethrough"),
             // Not Ctrl and an uppercase X, which is Cut with Caps Lock on
             {hash(CTRL & SHIFT, GDK_KEY_x), hash(CTRL & SHIFT, GDK_KEY_X)},
             wrap<&TextEditor::toggleAttribute<Text::STRIKETHROUGH>>},
            {Id::SUPERSCRIPT,
             "Ctrl+.",
             N_("Superscript"),
             {hash(CTRL, GDK_KEY_period)},
             wrap<&TextEditor::toggleAttribute<Text::SUPERSCRIPT>>},
            {Id::SUBSCRIPT,
             "Ctrl+,",
             N_("Subscript"),
             {hash(CTRL, GDK_KEY_comma)},
             wrap<&TextEditor::toggleAttribute<Text::SUBSCRIPT>>},
            {Id::HIGHLIGHT,
             "Ctrl+Shift+H",
             N_("Highlight"),
             // Without Shift: GTK may consume it when it produces the uppercase keyval
             {hash(CTRL & SHIFT, GDK_KEY_h), hash(CTRL & SHIFT, GDK_KEY_H), hash(CTRL, GDK_KEY_H)},
             wrap<&TextEditor::toggleHighlight>},
            {Id::LINK,
             "Ctrl+Shift+K",
             N_("Add or change a link"),
             {hash(CTRL & SHIFT, GDK_KEY_k), hash(CTRL & SHIFT, GDK_KEY_K), hash(CTRL, GDK_KEY_K)},
             wrap<&TextEditor::editLink>},
            {Id::LARGER_FONT,
             "Ctrl++",
             N_("Larger font"),
             {hash(CTRL, GDK_KEY_plus), hash(CTRL, GDK_KEY_equal), hash(CTRL, GDK_KEY_KP_Add)},
             wrap<&TextEditor::increaseFontSize>},
            {Id::SMALLER_FONT,
             "Ctrl+-",
             N_("Smaller font"),
             {hash(CTRL, GDK_KEY_minus), hash(CTRL, GDK_KEY_KP_Subtract)},
             wrap<&TextEditor::decreaseFontSize>},
            {Id::SELECT_ALL,
             "Ctrl+A",
             N_("Select all"),
             {hash(CTRL, GDK_KEY_a), hash(CTRL, GDK_KEY_slash)},
             wrap<&TextEditor::selectAtCursor, TextEditor::SelectType::ALL>},
            {Id::DELETE_WORD_BEFORE,
             "Ctrl+Backspace",
             N_("Delete the word before the cursor"),
             {hash(CTRL, GDK_KEY_BackSpace)},
             wrap<&TextEditor::deleteFromCursor, GTK_DELETE_WORD_ENDS, -1>},
            {Id::DELETE_WORD_AFTER,
             "Ctrl+Delete",
             N_("Delete the word after the cursor"),
             {hash(CTRL, GDK_KEY_Delete), hash(CTRL, GDK_KEY_KP_Delete)},
             wrap<&TextEditor::deleteFromCursor, GTK_DELETE_WORD_ENDS, 1>},
            {Id::DELETE_TO_PARAGRAPH_START,
             "Ctrl+Shift+Backspace",
             N_("Delete to the start of the paragraph"),
             {hash(CTRL & SHIFT, GDK_KEY_BackSpace)},
             wrap<&TextEditor::deleteFromCursor, GTK_DELETE_PARAGRAPH_ENDS, -1>},
            {Id::DELETE_TO_PARAGRAPH_END,
             "Ctrl+Shift+Delete",
             N_("Delete to the end of the paragraph"),
             {hash(CTRL & SHIFT, GDK_KEY_Delete), hash(CTRL & SHIFT, GDK_KEY_KP_Delete)},
             wrap<&TextEditor::deleteFromCursor, GTK_DELETE_PARAGRAPH_ENDS, 1>},
    };
    return list;
}

const TextEditor::KeyBindings TextEditor::keyBindings(
        {move_binding(NONE, Right, GTK_MOVEMENT_VISUAL_POSITIONS, 1),
         move_binding(NONE, Left, GTK_MOVEMENT_VISUAL_POSITIONS, -1),
         move_binding(CTRL, Right, GTK_MOVEMENT_WORDS, 1),
         move_binding(CTRL, Left, GTK_MOVEMENT_WORDS, -1),
         move_binding(NONE, Up, GTK_MOVEMENT_DISPLAY_LINES, -1),
         move_binding(NONE, Down, GTK_MOVEMENT_DISPLAY_LINES, 1),
         move_binding(CTRL, Up, GTK_MOVEMENT_PARAGRAPHS, -1),
         move_binding(CTRL, Down, GTK_MOVEMENT_PARAGRAPHS, 1),
         move_binding(NONE, Home, GTK_MOVEMENT_DISPLAY_LINE_ENDS, -1),
         move_binding(NONE, End, GTK_MOVEMENT_DISPLAY_LINE_ENDS, 1),
         move_binding(CTRL, Home, GTK_MOVEMENT_BUFFER_ENDS, -1),
         move_binding(CTRL, End, GTK_MOVEMENT_BUFFER_ENDS, 1),
         move_binding(NONE, Page_Up, GTK_MOVEMENT_PAGES, -1),
         move_binding(NONE, Page_Down, GTK_MOVEMENT_PAGES, 1),
         move_binding(CTRL, Page_Up, GTK_MOVEMENT_HORIZONTAL_PAGES, -1),
         move_binding(CTRL, Page_Down, GTK_MOVEMENT_HORIZONTAL_PAGES, 1),


         {KeyBindings::hash(NONE, GDK_KEY_Delete), wrap<&TextEditor::deleteFromCursor, GTK_DELETE_CHARS, 1>},
         {KeyBindings::hash(NONE, GDK_KEY_KP_Delete), wrap<&TextEditor::deleteFromCursor, GTK_DELETE_CHARS, 1>},

         {KeyBindings::hash(NONE, GDK_KEY_BackSpace), wrap<&TextEditor::backspace>},
         {KeyBindings::hash(SHIFT, GDK_KEY_BackSpace), wrap<&TextEditor::backspace>},


         {KeyBindings::hash(CTRL, GDK_KEY_z), KeyBindings::undo},
         // Shift may be consumed by GTK when it produces the uppercase keyval.
         {KeyBindings::hash(CTRL, GDK_KEY_Z), KeyBindings::redo},
         {KeyBindings::hash(CTRL & SHIFT, GDK_KEY_z), KeyBindings::redo},
         {KeyBindings::hash(CTRL & SHIFT, GDK_KEY_Z), KeyBindings::redo},
         {KeyBindings::hash(CTRL, GDK_KEY_y), KeyBindings::redo},
         {KeyBindings::hash(CTRL, GDK_KEY_Y), KeyBindings::redo},

         {KeyBindings::hash(CTRL, GDK_KEY_x), wrap<&TextEditor::cutToClipboard>},
         {KeyBindings::hash(NONE, GDK_KEY_Cut), wrap<&TextEditor::cutToClipboard>},
         {KeyBindings::hash(SHIFT, GDK_KEY_Delete), wrap<&TextEditor::cutToClipboard>},

         {KeyBindings::hash(CTRL, GDK_KEY_c), wrap<&TextEditor::copyToClipboard>},
         {KeyBindings::hash(NONE, GDK_KEY_Copy), wrap<&TextEditor::copyToClipboard>},
         {KeyBindings::hash(CTRL, GDK_KEY_Insert), wrap<&TextEditor::copyToClipboard>},

         {KeyBindings::hash(CTRL, GDK_KEY_v), wrap<&TextEditor::pasteFromClipboard>},
         {KeyBindings::hash(NONE, GDK_KEY_Paste), wrap<&TextEditor::pasteFromClipboard>},
         {KeyBindings::hash(SHIFT, GDK_KEY_Insert), wrap<&TextEditor::pasteFromClipboard>},

         {KeyBindings::hash(NONE, GDK_KEY_Insert), wrap<&TextEditor::toggleOverwrite>},
         {KeyBindings::hash(NONE, GDK_KEY_KP_Insert), wrap<&TextEditor::toggleOverwrite>},

         {KeyBindings::hash(NONE, GDK_KEY_Return), wrap<&TextEditor::linebreak>},
         {KeyBindings::hash(NONE, GDK_KEY_ISO_Enter), wrap<&TextEditor::linebreak>},
         {KeyBindings::hash(NONE, GDK_KEY_KP_Enter), wrap<&TextEditor::linebreak>},

         {KeyBindings::hash(NONE, GDK_KEY_Tab), wrap<&TextEditor::tabulation>},
         {KeyBindings::hash(NONE, GDK_KEY_KP_Tab), wrap<&TextEditor::tabulation>},
         {KeyBindings::hash(NONE, GDK_KEY_ISO_Left_Tab), wrap<&TextEditor::tabulation>},
         // Backwards tabulation (deindentation) is not implemented. Do as forward tabulation
         {KeyBindings::hash(SHIFT, GDK_KEY_Tab), wrap<&TextEditor::tabulation>},
         {KeyBindings::hash(SHIFT, GDK_KEY_KP_Tab), wrap<&TextEditor::tabulation>},
         {KeyBindings::hash(SHIFT, GDK_KEY_ISO_Left_Tab), wrap<&TextEditor::tabulation>}});
