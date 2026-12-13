#include "BareKeyShortcuts.h"

#include <algorithm>
#include <array>

#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/actions/ActionDatabase.h"
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "gui/toolbarMenubar/SizeOrFontItem.h"
#include "gui/toolbarMenubar/model/ColorPalette.h"
#include "util/i18n.h"

namespace xoj::keys {
namespace {

struct ToolBinding {
    guint keyval;
    const char* label;
    const char* description;
    ToolType tool;
    Action shape = Action::ENUMERATOR_COUNT;
};

constexpr ToolBinding toolBindings[] = {
        {GDK_KEY_v, "V", N_("Smart Select"), TOOL_SMART_SELECT},
        {GDK_KEY_g, "G", N_("Hand"), TOOL_HAND},
        {GDK_KEY_p, "P", N_("Freehand pen (leaves shapes)"), TOOL_PEN},
        {GDK_KEY_h, "H", N_("Highlighter"), TOOL_HIGHLIGHTER},
        {GDK_KEY_e, "E", N_("Eraser"), TOOL_ERASER},
        {GDK_KEY_t, "T", N_("Text"), TOOL_TEXT},
        {GDK_KEY_m, "M", N_("LaTeX"), TOOL_LATEX},
        {GDK_KEY_i, "I", N_("Image"), TOOL_IMAGE},
        {GDK_KEY_l, "L", N_("Laser Pointer"), TOOL_LASER_POINTER_PEN},
        {GDK_KEY_r, "R", N_("Rectangle"), TOOL_PEN, Action::TOOL_DRAW_RECTANGLE},
        {GDK_KEY_o, "O", N_("Ellipse / Circle"), TOOL_PEN, Action::TOOL_DRAW_ELLIPSE},
        {GDK_KEY_a, "A", N_("Arrow"), TOOL_PEN, Action::TOOL_DRAW_ARROW},
};

void selectTool(Control* control, const ToolBinding& binding) {
    auto* actions = control->getActionDatabase();
    auto* tools = control->getToolHandler();

    if (binding.shape != Action::ENUMERATOR_COUNT) {
        if (!actions->isActionEnabled(binding.shape)) {
            actions->fireChangeActionState(Action::SELECT_TOOL, binding.tool);
        }
        actions->fireChangeActionState(binding.shape, true);
        return;
    }

    actions->fireChangeActionState(Action::SELECT_TOOL, binding.tool);
    if (binding.tool == TOOL_PEN || binding.tool == TOOL_HIGHLIGHTER) {
        // These keys return to freehand when a drawing mode is active.
        constexpr std::array shapeActions{
                Action::TOOL_DRAW_LINE,
                Action::TOOL_DRAW_RECTANGLE,
                Action::TOOL_DRAW_ELLIPSE,
                Action::TOOL_DRAW_ARROW,
                Action::TOOL_DRAW_DOUBLE_ARROW,
                Action::TOOL_DRAW_COORDINATE_SYSTEM,
                Action::TOOL_DRAW_SHAPE_RECOGNIZER,
                Action::TOOL_DRAW_SPLINE,
        };
        const auto drawing = tools->getDrawingType();
        if (drawing >= DRAWING_TYPE_LINE) {
            actions->fireChangeActionState(shapeActions.at(drawing - DRAWING_TYPE_LINE), false);
        }
    }
}

/// On a non-Latin layout (Cyrillic, Greek, Thai, ...) the translated keyval never matches a bare key. Look for the
/// key's first Latin keyval in the other layout groups, so that the physical key keeps working.
guint latinKeyvalForKeycode(GdkDisplay* display, guint keycode, guint fallback) {
    GdkKeymapKey* keys = nullptr;
    guint* keyvals = nullptr;
    int count = 0;
    guint result = fallback;
    if (gdk_display_map_keycode(display, keycode, &keys, &keyvals, &count)) {
        for (int i = 0; i < count; i++) {
            if (keys[i].level == 0 && keyvals[i] != 0 && keyvals[i] <= 0x7f) {
                result = keyvals[i];
                break;
            }
        }
        g_free(keys);
        g_free(keyvals);
    }
    return result;
}

}  // namespace

std::vector<BareKeyBinding> bareKeyBindings() {
    std::vector<BareKeyBinding> bindings;
    for (const auto& binding: toolBindings) {
        bindings.push_back({binding.label, _(binding.description), _("Tools")});
    }
    bindings.push_back({"1–0", _("Select palette color"), _("Color & size")});
    bindings.push_back({"[ ]", _("Smaller / larger tool size or text"), _("Color & size")});
    bindings.push_back({"F", _("Toggle fill"), _("Color & size")});
    bindings.push_back({"?", _("Show keyboard shortcuts"), _("Help")});
    return bindings;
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
    if (keyval == GDK_KEY_question && (modifiers == 0 || modifiers == GDK_SHIFT_MASK)) {
        return gtk_widget_activate_action(canvas, "win.show-shortcuts", nullptr);
    }
    if (modifiers != 0) {
        return false;
    }

    if (keyval > 0x7f && keycode != 0) {
        keyval = latinKeyvalForKeycode(gtk_widget_get_display(canvas), keycode, keyval);
    }
    keyval = gdk_keyval_to_lower(keyval);
    auto* actions = control->getActionDatabase();
    for (const auto& binding: toolBindings) {
        if (binding.keyval == keyval) {
            if (!actions->isActionEnabled(Action::SELECT_TOOL)) {
                return false;
            }
            selectTool(control, binding);
            return true;
        }
    }

    auto* tools = control->getToolHandler();
    if (keyval >= GDK_KEY_0 && keyval <= GDK_KEY_9 && actions->isActionEnabled(Action::TOOL_COLOR)) {
        const auto& palette = control->getPalette();
        if (palette.size() == 0) {
            return false;
        }
        const auto index = (keyval - GDK_KEY_0 + 9) % 10;
        // Toolbar swatches also wrap for palettes with fewer than ten colors.
        actions->fireChangeActionState(Action::TOOL_COLOR, palette.getColorAt(index % palette.size()).getColor());
        return true;
    }
    if ((keyval == GDK_KEY_bracketleft || keyval == GDK_KEY_bracketright) && tools->getToolType() == TOOL_TEXT &&
        actions->isActionEnabled(Action::FONT)) {
        xoj::font::stepSize(G_ACTION(actions->getAction(Action::FONT).get()), keyval == GDK_KEY_bracketright ? 1 : -1);
        return true;
    }
    if ((keyval == GDK_KEY_bracketleft || keyval == GDK_KEY_bracketright) &&
        actions->isActionEnabled(Action::TOOL_SIZE)) {
        const int step = keyval == GDK_KEY_bracketright ? 1 : -1;
        const auto size =
                static_cast<ToolSize>(std::clamp(tools->getSize() + step, static_cast<int>(TOOL_SIZE_VERY_FINE),
                                                 static_cast<int>(TOOL_SIZE_VERY_THICK)));
        actions->fireChangeActionState(Action::TOOL_SIZE, size);
        return true;
    }
    if (keyval == GDK_KEY_f && actions->isActionEnabled(Action::TOOL_FILL)) {
        actions->fireChangeActionState(Action::TOOL_FILL, tools->getFill() == -1);
        return true;
    }
    return false;
}

}  // namespace xoj::keys
