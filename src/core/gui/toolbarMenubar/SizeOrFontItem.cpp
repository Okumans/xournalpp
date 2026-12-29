#include "SizeOrFontItem.h"

#include <algorithm>  // for upper_bound
#include <array>      // for array
#include <cmath>      // for lround
#include <iterator>   // for prev
#include <string>     // for string
#include <utility>    // for move
#include <vector>     // for vector, erase

#include <pango/pango.h>

#include "control/ToolEnums.h"               // for ToolType
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "control/canvastool/CanvasTool.h"
#include "control/canvastool/CanvasToolRegistry.h"
#include "enums/Action.enum.h"               // for Action, Action_toString
#include "gui/toolbarMenubar/SizeDot.h"      // for newSizeDot, newSizeDotFollowing, toolSizeName
#include "gui/toolbarMenubar/ToolbarIcon.h"  // for TOOLBAR_ICON_SIZE
#include "util/GVariantTemplate.h"           // for getGVariantValue
#include "util/GtkUtil.h"                    // for setAccessibleLabel, setWidgetFollowActionEnabled, ...
#include "util/i18n.h"                       // for _
#include "util/raii/GVariantSPtr.h"

namespace {
bool textEditing = false;
std::vector<GtkStack*> liveStacks;  // every size/font stack on screen; removed again when destroyed
void showPageForTool(GtkStack* stack);
}  // namespace

namespace xoj::font {
void setTextEditing(bool editing) {
    if (textEditing == editing) {
        return;
    }
    textEditing = editing;
    for (GtkStack* stack: liveStacks) {
        showPageForTool(stack);
    }
}

void stepSize(GAction* fontAction, int direction) {
    const auto& steps = FONT_SIZE_STEPS;
    xoj::util::GVariantSPtr state(g_action_get_state(fontAction), xoj::util::adopt);
    const char* str = state ? g_variant_get_string(state.get(), nullptr) : nullptr;
    if (!str || !*str) {
        return;
    }
    PangoFontDescription* desc = pango_font_description_from_string(str);
    const int current = static_cast<int>(std::lround(pango_font_description_get_size(desc) / double(PANGO_SCALE)));
    int next = current;
    if (direction > 0) {
        auto it = std::upper_bound(steps.begin(), steps.end(), current);
        next = it == steps.end() ? steps.back() : *it;
    } else {
        auto it = std::lower_bound(steps.begin(), steps.end(), current);
        next = it == steps.begin() ? steps.front() : *std::prev(it);
    }
    if (next != current) {
        pango_font_description_set_size(desc, next * PANGO_SCALE);
        gchar* out = pango_font_description_to_string(desc);
        g_action_change_state(fontAction, g_variant_new_string(out));
        g_free(out);
    }
    pango_font_description_free(desc);
}
}  // namespace xoj::font

namespace {
constexpr const char* SIZES_PAGE = "sizes";
constexpr const char* FONT_PAGE = "font";

/// The font while a text is written, or by the tool which writes new ones
void showPageForTool(GtkStack* stack) {
    auto* selectTool = G_ACTION(g_object_get_data(G_OBJECT(stack), "xopp-select-tool"));
    const auto* tools =
            static_cast<const xoj::canvastool::CanvasToolRegistry*>(g_object_get_data(G_OBJECT(stack), "xopp-tools"));
    xoj::util::GVariantSPtr state(g_action_get_state(selectTool), xoj::util::adopt);
    const bool text = textEditing || (state && tools->of(getGVariantValue<ToolType>(state.get())).formatsNewText());
    gtk_stack_set_visible_child_name(stack, text ? FONT_PAGE : SIZES_PAGE);
}

/// The popover with the five sizes, linked toggles on the win.tool-size action. Picking one closes the popover.
GtkWidget* newSizePopover() {
    GtkWidget* popover = gtk_popover_new();
    gtk_widget_set_name(popover, "toolSizePopover");
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(box, "linked");
    for (int i = TOOL_SIZE_VERY_FINE; i <= TOOL_SIZE_VERY_THICK; ++i) {
        const auto size = static_cast<ToolSize>(i);
        GtkWidget* btn = gtk_toggle_button_new();
        gtk_widget_set_name(btn, (std::string("toolSize-") + toolSizeToString(size).data()).c_str());
        gtk_widget_set_focus_on_click(btn, false);
        gtk_button_set_child(GTK_BUTTON(btn), xoj::toolbar::newSizeDot(size, xoj::toolbar::TOOLBAR_ICON_SIZE));
        gtk_widget_set_tooltip_text(btn, xoj::toolbar::toolSizeName(size));
        xoj::util::gtk::setAccessibleLabel(btn, xoj::toolbar::toolSizeName(size));
        gtk_actionable_set_action_name(GTK_ACTIONABLE(btn),
                                       (std::string("win.") + Action_toString(Action::TOOL_SIZE)).c_str());
        gtk_actionable_set_action_target_value(GTK_ACTIONABLE(btn), makeGVariant(size));
        xoj::util::gtk::setToggleButtonUnreleasable(GTK_TOGGLE_BUTTON(btn));
        g_signal_connect_swapped(btn, "clicked", G_CALLBACK(gtk_popover_popdown), popover);
        gtk_box_append(GTK_BOX(box), btn);
    }
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    // The popover focuses its first or last toggle on its own, which then looks pressed: focus the current size
    g_signal_connect_after(popover, "map", G_CALLBACK(+[](GtkWidget*, gpointer b) {
                               for (GtkWidget* c = gtk_widget_get_first_child(GTK_WIDGET(b)); c;
                                    c = gtk_widget_get_next_sibling(c)) {
                                   if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c))) {
                                       gtk_widget_grab_focus(c);
                                       return;
                                   }
                               }
                           }),
                           box);
    return popover;
}

/// One flat menu button: the dot of the current size, the five sizes in its popover
GtkWidget* newSizeButton(GAction* sizeAction, bool horizontal) {
    GtkWidget* btn = gtk_menu_button_new();
    gtk_widget_set_name(btn, "toolSizeButton");
    gtk_widget_add_css_class(btn, "flat");
    gtk_widget_set_focus_on_click(btn, false);
    gtk_widget_set_halign(btn, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(btn, GTK_ALIGN_CENTER);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(btn),
                              xoj::toolbar::newSizeDotFollowing(sizeAction, xoj::toolbar::TOOLBAR_ICON_SIZE));
    gtk_menu_button_set_always_show_arrow(GTK_MENU_BUTTON(btn), true);
    gtk_menu_button_set_direction(GTK_MENU_BUTTON(btn), horizontal ? GTK_ARROW_DOWN : GTK_ARROW_RIGHT);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(btn), newSizePopover());
    gtk_widget_set_tooltip_text(btn, _("Stroke width"));
    xoj::util::gtk::setAccessibleLabel(btn, _("Stroke width"));
    xoj::util::gtk::setWidgetFollowActionEnabled(btn, sizeAction);
    return btn;
}

GtkWidget* stepButton(const char* icon, const char* tooltip, GAction* fontAction, int direction) {
    GtkWidget* btn = gtk_button_new_from_icon_name(icon);
    gtk_widget_set_tooltip_text(btn, tooltip);
    gtk_widget_set_focus_on_click(btn, false);
    gtk_widget_add_css_class(btn, "flat");
    g_object_set_data(G_OBJECT(btn), "xopp-step", GINT_TO_POINTER(direction));
    g_signal_connect(btn, "clicked", G_CALLBACK(+[](GtkButton* b, gpointer action) {
                         xoj::font::stepSize(G_ACTION(action),
                                             GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "xopp-step")));
                     }),
                     fontAction);
    xoj::util::gtk::setWidgetFollowActionEnabled(btn, fontAction);
    return btn;
}
}  // namespace

SizeOrFontItem::SizeOrFontItem(std::string id, ActionDatabase& db, const xoj::canvastool::CanvasToolRegistry& tools,
                               std::unique_ptr<AbstractToolItem> font):
        AbstractToolItem(std::move(id), Category::TOOLS),
        tools(tools),
        font(std::move(font)),
        selectTool(db.getAction(Action::SELECT_TOOL)),
        fontAction(db.getAction(Action::FONT)),
        sizeAction(db.getAction(Action::TOOL_SIZE)) {}

SizeOrFontItem::~SizeOrFontItem() = default;

auto SizeOrFontItem::getToolDisplayName() const -> std::string { return _("Tool size / text font"); }

auto SizeOrFontItem::getNewToolIcon() const -> GtkWidget* {
    // The same painted dot as the header button, not the colour icon themes' thickness icon
    return xoj::toolbar::newSizeDot(TOOL_SIZE_MEDIUM, xoj::toolbar::TOOLBAR_ICON_SIZE);
}

auto SizeOrFontItem::createItem(bool horizontal) -> xoj::util::WidgetSPtr {
    GtkWidget* sizesButton = newSizeButton(G_ACTION(sizeAction.get()), horizontal);
    if (!horizontal) {
        // A vertical toolbar has no room for a font name; the sizes stay, the font is on Ctrl+T.
        return xoj::util::WidgetSPtr(sizesButton, xoj::util::adopt);
    }

    GtkWidget* fontBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_add_css_class(fontBox, "size-or-font");
    gtk_widget_set_halign(fontBox, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(fontBox, GTK_ALIGN_CENTER);
    GAction* fa = G_ACTION(fontAction.get());
    gtk_box_append(GTK_BOX(fontBox), stepButton("list-remove-symbolic", _("Smaller text ( [ )"), fa, -1));
    auto fontWidget = font->createItem(true);
    // The font dialog button wraps a GtkButton that takes the focus on click; keep the keyboard on the canvas.
    gtk_widget_set_focus_on_click(fontWidget.get(), false);
    for (GtkWidget* c = gtk_widget_get_first_child(fontWidget.get()); c; c = gtk_widget_get_next_sibling(c)) {
        gtk_widget_set_focus_on_click(c, false);
    }
    gtk_box_append(GTK_BOX(fontBox), fontWidget.get());
    gtk_box_append(GTK_BOX(fontBox), stepButton("list-add-symbolic", _("Larger text ( ] )"), fa, 1));

    GtkWidget* stack = gtk_stack_new();
    gtk_stack_set_hhomogeneous(GTK_STACK(stack), true);  // same width either way: the centered strip stays put
    gtk_stack_set_transition_type(GTK_STACK(stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    gtk_stack_set_transition_duration(GTK_STACK(stack), 120);
    // The slot is as wide as the font controls; the narrower size button sits at its start, right after the
    // preceding item, so the spare room trails off into the empty header instead of opening a gap on both sides.
    gtk_widget_set_halign(sizesButton, GTK_ALIGN_START);
    gtk_stack_add_named(GTK_STACK(stack), sizesButton, SIZES_PAGE);
    gtk_stack_add_named(GTK_STACK(stack), fontBox, FONT_PAGE);
    g_object_set_data_full(G_OBJECT(stack), "xopp-select-tool", g_object_ref(selectTool.get()), g_object_unref);
    g_object_set_data(G_OBJECT(stack), "xopp-tools", const_cast<xoj::canvastool::CanvasToolRegistry*>(&tools));
    showPageForTool(GTK_STACK(stack));
    liveStacks.push_back(GTK_STACK(stack));
    g_object_weak_ref(
            G_OBJECT(stack),
            +[](gpointer, GObject* dead) { std::erase(liveStacks, reinterpret_cast<GtkStack*>(dead)); }, nullptr);
    g_signal_connect_object(selectTool.get(), "notify::state",
                            G_CALLBACK(+[](GObject*, GParamSpec*, gpointer s) { showPageForTool(GTK_STACK(s)); }),
                            stack, GConnectFlags(0));
    return xoj::util::WidgetSPtr(stack, xoj::util::adopt);
}
