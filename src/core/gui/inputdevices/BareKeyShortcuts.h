#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <gdk/gdk.h>
#include <glib.h>

class Control;

/**
 * Registry of the keyboard commands that are not plain menu accelerators.
 *
 * One declarative table (BareKeyShortcuts.cpp) drives the bare-key dispatcher, the rows of the shortcut sheet and the
 * key hints of the command palette, so they cannot drift apart.
 */
namespace xoj::keys {

struct BareKeyBinding {
    const char* keyLabel;     ///< Key cap text, e.g. "P", "1–0", "[ ]"
    const char* description;  ///< Translated
    const char* group;        ///< Translated
    const char* action;       ///< Prefixed action the key triggers, e.g. "win.select-tool"
    gint64 target;            ///< uint64 target of `action` as used by the menu item, or -1 for none
};

/// The bare keys, in display order.
std::vector<BareKeyBinding> bareKeyBindings();

/// A row of the keyboard shortcut sheet that is not a menu command.
struct SheetEntry {
    const char* keyLabel;     ///< Literal key cap, or nullptr when the keys are the accelerators of `action`
    const char* description;  ///< Translated
    const char* group;        ///< Translated
    const char* action;       ///< Prefixed action (accelerator rows) or the action the bare key triggers; may be null
    bool bareKey;             ///< Row of bareKeyBindings()
};

/// Every sheet row not coming from the menu model, in display order: bare keys, window-level accelerators, keys
/// that trigger no action (Esc) and the commands of the text editor.
std::vector<SheetEntry> sheetEntries();

/// Is this action listed by sheetEntries() with a description of its own? The sheet then skips its menu item.
bool isSheetAction(const std::string& action);

/// The title of the sheet group of the Shape tool (the kinds of shape: keys R, O, A and the menu accelerators)
std::string shapeGroupTitle();

/// Does this prefixed action ("win.tool-draw-ellipse") select the Shape tool with a kind of shape?
bool isShapeAction(const std::string& action);

/// The key caps of a key label: "Shift+I" -> {"Shift", "I"}; a single key ("+", "[ ]", "1–0") stays one cap.
std::vector<std::string> keyCaps(std::string_view label);

/// The bare key that triggers the menu command `action` + `target` (as in the menu item), if any.
std::optional<std::string> bareKeyFor(const std::string& action, GVariant* target);

/// On a layout without Latin letters (Cyrillic, Greek, Thai, ...) the keyval of a key never matches a letter or digit.
/// @return the first Latin keyval of the same physical key in another layout group, else `fallback`
guint latinKeyval(GdkDisplay* display, guint keycode, int level, guint fallback);

/// Handles a bare tool/color/size key. Normally only while the canvas has focus; with fromChrome the caller has
/// already checked that focus sits on a toolbar or header widget (never a text field).
/// The hardware keycode (0 if unknown) lets the keys work on layouts without Latin letters (Cyrillic, Greek, ...).
bool handleBareKey(Control* control, guint keyval, GdkModifierType state, bool fromChrome = false, guint keycode = 0);

}  // namespace xoj::keys
