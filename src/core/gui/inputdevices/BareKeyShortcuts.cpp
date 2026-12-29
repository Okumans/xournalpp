#include "BareKeyShortcuts.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "control/Control.h"
#include "control/ShapeToolKind.h"
#include "control/ToolHandler.h"
#include "control/actions/ActionDatabase.h"
#include "control/tools/TextEditor.h"
#include "control/toolstyle/StyleDialogs.h"  // for StyleDialogs
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "gui/toolbarMenubar/SizeOrFontItem.h"
#include "gui/toolbarMenubar/model/ColorPalette.h"
#include "util/i18n.h"

namespace xoj::keys {
namespace {

constexpr const char* GROUP_TOOLS = N_("Tools");
constexpr const char* GROUP_SHAPE = N_("Shape");
constexpr const char* GROUP_COLOR_SIZE = N_("Color & size");
constexpr const char* GROUP_WINDOW = N_("Window");
constexpr const char* GROUP_NAVIGATION = N_("Navigation & editing");
constexpr const char* GROUP_TEXT_EDITING = N_("Text editing");

constexpr const char* ACTION_PREFIX = "win.";
constexpr gint64 NO_TARGET = -1;

enum class Kind {
    BARE,     ///< A key (or key range) without modifiers, dispatched by handleBareKey()
    ACCEL,    ///< Sheet row for the accelerator of `action`, which the sheet lists here instead of with its menu
    LITERAL,  ///< Row of the shortcut sheet for a key that triggers no action of its own
};

/// Inclusive range of keyvals (first == last for a single key). first == 0: unused.
struct KeySpan {
    guint first = 0;
    guint last = 0;
};

/// How a bare key treats Shift.
enum class Shift : uint8_t {
    NONE,      ///< Only without Shift (I), so the shifted key can mean something else
    ANY,       ///< With or without Shift, for keys that need Shift to be typed on some layouts (?, :, /)
    REQUIRED,  ///< Only with Shift held (Shift+I, Shift+J)
};

struct Entry;
using Handler = bool (*)(Control* control, GtkWidget* canvas, const Entry& entry, guint keyval);

/// One shortcut. Everything the dispatcher, the shortcut sheet and the command palette know about it is here.
struct Entry {
    Kind kind;
    const char* keyLabel;           ///< Key cap text. nullptr for ACCEL rows: the keys are the accelerators of `action`
    const char* description;        ///< N_(); TOOL_NAME: the name of the tool in `target`
    const char* group;              ///< N_()
    const char* action;             ///< Prefixed action name the key triggers (BARE) or the sheet row is about (ACCEL)
    gint64 target = NO_TARGET;      ///< uint64 target of the menu item the key stands for, or NO_TARGET
    std::array<KeySpan, 2> keys{};  ///< BARE: the keyvals handled (lowercase)
    Shift shift = Shift::NONE;      ///< BARE: how Shift is treated
    bool hint = false;      ///< BARE: show the key in the command palette next to the menu command action+target
    Handler run = nullptr;  ///< BARE: what the key does
};

bool runTool(Control* control, GtkWidget* canvas, const Entry& entry, guint keyval);
bool runShape(Control* control, GtkWidget* canvas, const Entry& entry, guint keyval);
bool runColor(Control* control, GtkWidget* canvas, const Entry& entry, guint keyval);
bool runSize(Control* control, GtkWidget* canvas, const Entry& entry, guint keyval);
bool runFill(Control* control, GtkWidget* canvas, const Entry& entry, guint keyval);
bool runShortcutSheet(Control* control, GtkWidget* canvas, const Entry& entry, guint keyval);
bool runPickColor(Control* control, GtkWidget* canvas, const Entry& entry, guint keyval);
bool runAction(Control* control, GtkWidget* canvas, const Entry& entry, guint keyval);

/// A row of a tool which says nothing but the tool's name
constexpr const char* TOOL_NAME = nullptr;

constexpr Entry toolKey(guint keyval, const char* label, const char* description, ToolType tool, bool hint = true) {
    return {Kind::BARE,  label, description, GROUP_TOOLS, "win.select-tool", tool, {KeySpan{keyval, keyval}},
            Shift::NONE, hint,  runTool};
}

/// Shapes are drawn with the Shape tool: `action` is the boolean shape kind action (it selects the Shape tool).
constexpr Entry shapeKey(guint keyval, const char* label, const char* description, const char* action) {
    return {Kind::BARE,  label, description, GROUP_SHAPE, action, NO_TARGET, {KeySpan{keyval, keyval}},
            Shift::NONE, true,  runShape};
}

/// A key that activates a parameterless window action (navigation, undo, search...).
constexpr Entry actionKey(guint keyval, const char* label, const char* description, const char* action,
                          Shift shift = Shift::NONE) {
    return {Kind::BARE, label, description, GROUP_NAVIGATION, action, NO_TARGET, {KeySpan{keyval, keyval}},
            shift,      true,  runAction};
}

/// The same tool key but only with Shift held (Shift+I for Image next to I for Text).
constexpr Entry shiftedToolKey(guint keyval, const char* label, const char* description, ToolType tool) {
    return {Kind::BARE,      label, description, GROUP_TOOLS, "win.select-tool", tool, {KeySpan{keyval, keyval}},
            Shift::REQUIRED, true,  runTool};
}

constexpr Entry registry[] = {
        toolKey(GDK_KEY_v, "V", TOOL_NAME, TOOL_SMART_SELECT),
        toolKey(GDK_KEY_g, "G", TOOL_NAME, TOOL_HAND),
        toolKey(GDK_KEY_p, "P", N_("Pen (leaves shapes)"), TOOL_PEN),
        toolKey(GDK_KEY_h, "H", TOOL_NAME, TOOL_HIGHLIGHTER),
        toolKey(GDK_KEY_e, "E", TOOL_NAME, TOOL_ERASER),
        toolKey(GDK_KEY_i, "I", TOOL_NAME, TOOL_TEXT),
        toolKey(GDK_KEY_t, "T", N_("Text (same as I)"), TOOL_TEXT, /*hint=*/false),
        toolKey(GDK_KEY_m, "M", TOOL_NAME, TOOL_LATEX),
        shiftedToolKey(GDK_KEY_i, "Shift+I", TOOL_NAME, TOOL_IMAGE),
        toolKey(GDK_KEY_l, "L", TOOL_NAME, TOOL_LASER_POINTER_PEN),
        shapeKey(GDK_KEY_r, "R", N_("Rectangle"), "win.tool-draw-rectangle"),
        shapeKey(GDK_KEY_o, "O", N_("Ellipse / Circle"), "win.tool-draw-ellipse"),
        shapeKey(GDK_KEY_a, "A", N_("Arrow"), "win.tool-draw-arrow"),
        {Kind::BARE,
         "1–0",
         N_("Select palette color"),
         GROUP_COLOR_SIZE,
         "win.tool-color",
         NO_TARGET,
         {KeySpan{GDK_KEY_0, GDK_KEY_9}},
         Shift::NONE,
         false,
         runColor},
        {Kind::BARE,
         "[ ]",
         N_("Smaller / larger tool size or text"),
         GROUP_COLOR_SIZE,
         "win.tool-size",
         NO_TARGET,
         {KeySpan{GDK_KEY_bracketleft, GDK_KEY_bracketleft}, KeySpan{GDK_KEY_bracketright, GDK_KEY_bracketright}},
         Shift::NONE,
         false,
         runSize},
        {Kind::BARE,
         "F",
         N_("Toggle fill"),
         GROUP_COLOR_SIZE,
         "win.tool-fill",
         NO_TARGET,
         {KeySpan{GDK_KEY_f, GDK_KEY_f}},
         Shift::NONE,
         true,
         runFill},

        {Kind::BARE,
         "C",
         N_("Pick color from page"),
         GROUP_COLOR_SIZE,
         "win.pick-color",
         NO_TARGET,
         {KeySpan{GDK_KEY_c, GDK_KEY_c}},
         Shift::NONE,
         true,
         runPickColor},

        actionKey(GDK_KEY_j, "Shift+J", N_("Next page"), "win.goto-next", Shift::REQUIRED),
        actionKey(GDK_KEY_k, "Shift+K", N_("Previous page"), "win.goto-previous", Shift::REQUIRED),
        actionKey(GDK_KEY_colon, ":", N_("Go to page"), "win.goto-page", Shift::ANY),
        actionKey(GDK_KEY_u, "U", N_("Undo"), "win.undo"),
        actionKey(GDK_KEY_slash, "/", N_("Search"), "win.search", Shift::ANY),

        {Kind::ACCEL, nullptr, N_("Command palette"), GROUP_WINDOW, "win.command-palette"},
        {Kind::ACCEL, nullptr, N_("Keyboard shortcuts"), GROUP_WINDOW, "win.show-shortcuts"},
        {Kind::BARE,
         "?",
         N_("Keyboard shortcuts (outside text)"),
         GROUP_WINDOW,
         "win.show-shortcuts",
         NO_TARGET,
         {KeySpan{GDK_KEY_question, GDK_KEY_question}},
         Shift::ANY,
         true,
         runShortcutSheet},
        {Kind::ACCEL, nullptr, N_("Main menu"), GROUP_WINDOW, "win.main-menu"},
        {Kind::LITERAL, "Esc", N_("Close popover, finish editing, clear selection, else default tool"), GROUP_WINDOW,
         nullptr},
};

bool matches(const Entry& entry, guint keyval) {
    return entry.kind == Kind::BARE && std::any_of(entry.keys.begin(), entry.keys.end(), [&](const KeySpan& span) {
               return span.first != 0 && keyval >= span.first && keyval <= span.last;
           });
}

/// "win.tool-draw-rectangle" -> Action::TOOL_DRAW_RECTANGLE
Action actionOf(const Entry& entry) {
    xoj_assert(std::string_view(entry.action).starts_with(ACTION_PREFIX));
    return Action_fromString(std::string_view(entry.action).substr(std::string_view(ACTION_PREFIX).size()))
            .value_or(Action::ENUMERATOR_COUNT);
}

bool runTool(Control* control, GtkWidget*, const Entry& entry, guint) {
    auto* actions = control->getActionDatabase();
    if (!actions->isActionEnabled(Action::SELECT_TOOL)) {
        return false;
    }
    const auto tool = static_cast<ToolType>(entry.target);
    actions->fireChangeActionState(Action::SELECT_TOOL, tool);
    constexpr unsigned int DRAWING_MODES = TOOL_CAP_SPLINE | TOOL_CAP_RECOGNIZER | TOOL_CAP_COORDINATE_SYSTEM;
    if (xoj::tool::typeToCapabilities(tool) & DRAWING_MODES) {
        // These keys return to freehand when a drawing mode is active.
        const Action shapeAction = xoj::tool::drawingTypeAction(control->getToolHandler()->getDrawingType());
        if (shapeAction != Action::ENUMERATOR_COUNT) {
            actions->fireChangeActionState(shapeAction, false);
        }
    }
    return true;
}

bool runShape(Control* control, GtkWidget*, const Entry& entry, guint) {
    auto* actions = control->getActionDatabase();
    if (!actions->isActionEnabled(Action::SELECT_TOOL)) {
        return false;
    }
    // Selects the Shape tool with that kind
    actions->fireChangeActionState(actionOf(entry), true);
    return true;
}

bool runColor(Control* control, GtkWidget*, const Entry&, guint keyval) {
    auto* actions = control->getActionDatabase();
    if (!actions->isActionEnabled(Action::TOOL_COLOR)) {
        return false;
    }
    const auto& palette = control->getPalette();
    if (palette.size() == 0) {
        return false;
    }
    const auto index = (keyval - GDK_KEY_0 + 9) % 10;
    // Toolbar swatches also wrap for palettes with fewer than ten colors.
    actions->fireChangeActionState(Action::TOOL_COLOR, palette.getColorAt(index % palette.size()).getColor());
    return true;
}

bool runSize(Control* control, GtkWidget*, const Entry&, guint keyval) {
    auto* actions = control->getActionDatabase();
    auto* tools = control->getToolHandler();
    const int step = keyval == GDK_KEY_bracketright ? 1 : -1;
    if (tools->activeCanvasTool().formatsNewText() && actions->isActionEnabled(Action::FONT)) {
        xoj::font::stepSize(G_ACTION(actions->getAction(Action::FONT).get()), step);
        return true;
    }
    if (actions->isActionEnabled(Action::TOOL_SIZE)) {
        const auto size =
                static_cast<ToolSize>(std::clamp(tools->getSize() + step, static_cast<int>(TOOL_SIZE_VERY_FINE),
                                                 static_cast<int>(TOOL_SIZE_VERY_THICK)));
        actions->fireChangeActionState(Action::TOOL_SIZE, size);
        return true;
    }
    return false;
}

bool runFill(Control* control, GtkWidget*, const Entry&, guint) {
    auto* actions = control->getActionDatabase();
    if (!actions->isActionEnabled(Action::TOOL_FILL)) {
        return false;
    }
    actions->fireChangeActionState(Action::TOOL_FILL, control->getToolHandler()->getFill() == -1);
    return true;
}

bool runPickColor(Control* control, GtkWidget*, const Entry&, guint) {
    control->getStyleDialogs().beginColorPick();
    return true;
}

bool runAction(Control*, GtkWidget* canvas, const Entry& entry, guint) {
    return gtk_widget_activate_action(canvas, entry.action, nullptr);
}

bool runShortcutSheet(Control*, GtkWidget* canvas, const Entry& entry, guint) {
    return gtk_widget_activate_action(canvas, entry.action, nullptr);
}

/// On a non-Latin layout (Cyrillic, Greek, Thai, ...) the translated keyval never matches a bare key. Look for the
/// key's first Latin keyval in the other layout groups, so that the physical key keeps working.
guint latinKeyvalForKeycode(GdkDisplay* display, guint keycode, int targetLevel, guint fallback) {
    GdkKeymapKey* keys = nullptr;
    guint* keyvals = nullptr;
    int count = 0;
    guint result = fallback;
    if (gdk_display_map_keycode(display, keycode, &keys, &keyvals, &count)) {
        for (int i = 0; i < count; i++) {
            if (keys[i].level == targetLevel && keyvals[i] != 0 && keyvals[i] <= 0x7f) {
                result = keyvals[i];
                break;
            }
        }
        g_free(keys);
        g_free(keyvals);
    }
    return result;
}

const char* describe(const Entry& entry) {
    return entry.description ? _(entry.description) :
                               xoj::tool::getToolDisplayName(static_cast<ToolType>(entry.target));
}

}  // namespace

std::vector<BareKeyBinding> bareKeyBindings() {
    std::vector<BareKeyBinding> bindings;
    for (const auto& entry: registry) {
        if (entry.kind == Kind::BARE) {
            bindings.push_back({entry.keyLabel, describe(entry), _(entry.group), entry.action, entry.target});
        }
    }
    return bindings;
}

std::vector<SheetEntry> sheetEntries() {
    std::vector<SheetEntry> rows;
    for (const auto& entry: registry) {
        rows.push_back({entry.keyLabel, describe(entry), _(entry.group), entry.action, entry.kind == Kind::BARE});
    }
    for (const auto& s: TextEditor::shortcuts()) {
        rows.push_back({s.keys, s.description, _(GROUP_TEXT_EDITING), nullptr, false});
    }
    return rows;
}

bool isSheetAction(const std::string& action) {
    return std::any_of(std::begin(registry), std::end(registry),
                       [&](const Entry& e) { return e.kind == Kind::ACCEL && action == e.action; });
}

std::string shapeGroupTitle() { return _(GROUP_SHAPE); }

bool isShapeAction(const std::string& action) {
    if (!action.starts_with(ACTION_PREFIX)) {
        return false;
    }
    const auto a = Action_fromString(std::string_view(action).substr(std::string_view(ACTION_PREFIX).size()));
    if (!a) {
        return false;
    }
    for (size_t i = 0; i < SHAPE_TOOL_KIND_COUNT; ++i) {
        if (getShapeToolKindSpec(static_cast<ShapeToolKind>(i)).action == *a) {
            return true;
        }
    }
    return false;
}

std::optional<std::string> bareKeyFor(const std::string& action, GVariant* target) {
    for (const auto& entry: registry) {
        if (entry.kind != Kind::BARE || !entry.hint || action != entry.action) {
            continue;
        }
        const bool sameTarget = entry.target == NO_TARGET ?
                                        target == nullptr :
                                        target && g_variant_is_of_type(target, G_VARIANT_TYPE_UINT64) &&
                                                g_variant_get_uint64(target) == static_cast<guint64>(entry.target);
        if (sameTarget) {
            return entry.keyLabel;
        }
    }
    return std::nullopt;
}

auto keyCaps(std::string_view label) -> std::vector<std::string> {
    std::vector<std::string> caps;
    size_t start = 0;
    for (size_t plus = label.find('+', 1); plus != std::string_view::npos && plus + 1 < label.size();
         plus = label.find('+', start + 1)) {
        caps.emplace_back(label.substr(start, plus - start));
        start = plus + 1;
    }
    caps.emplace_back(label.substr(start));
    return caps;
}

bool handleBareKey(Control* control, guint keyval, GdkModifierType state, bool fromChrome, guint keycode) {
    auto* window = control->getWindow();
    if (!window) {
        return false;
    }
    auto* canvas = window->getXournal()->getWidget();
    if ((!fromChrome && gtk_window_get_focus(GTK_WINDOW(window->getWindow())) != canvas) || control->getTextEditor()) {
        return false;
    }

    const auto modifiers = state & gtk_accelerator_get_default_mod_mask();
    if (modifiers != 0 && modifiers != GDK_SHIFT_MASK) {
        return false;
    }

    if (keyval > 0x7f && keycode != 0) {
        const int targetLevel = (modifiers & GDK_SHIFT_MASK) ? 1 : 0;
        keyval = latinKeyvalForKeycode(gtk_widget_get_display(canvas), keycode, targetLevel, keyval);
    }
    keyval = gdk_keyval_to_lower(keyval);
    for (const auto& entry: registry) {
        if (!matches(entry, keyval)) {
            continue;
        }
        const bool shifted = (modifiers & GDK_SHIFT_MASK) != 0;
        const bool accepted = entry.shift == Shift::ANY || (entry.shift == Shift::REQUIRED) == shifted;
        if (accepted) {
            return entry.run(control, canvas, entry, keyval);
        }
        // Same key, other Shift state: a later entry (I / Shift+I) may take it.
    }
    return false;
}

}  // namespace xoj::keys
