#include "ShapeStyleBar.h"

#include <algorithm>  // for find, max
#include <cmath>      // for abs, lround, round
#include <cstdint>    // for uint8_t, uint32_t
#include <iterator>   // for size
#include <memory>     // for make_shared, make_unique
#include <string>     // for string, to_string
#include <utility>    // for move, pair
#include <vector>     // for vector

#include <gio/gio.h>  // for GCancellable

#include "control/ToolEnums.h"                      // for ToolSize
#include "gui/shapestyle/ShapeStylePreview.h"       // for newCorners, newPathMode, newHead, newNoFill
#include "gui/shapestyle/StyleRowBox.h"             // for XojStyleRowBox
#include "gui/toolbarMenubar/SizeDot.h"             // for newSizeDot, toolSizeName
#include "gui/toolbarMenubar/SizeOrFontItem.h"      // for FONT_SIZE_STEPS
#include "gui/toolbarMenubar/icon/ColorIcon.h"      // for newGtkImage
#include "gui/toolbarMenubar/model/ColorPalette.h"  // for Palette
#include "model/LineStyle.h"                        // for LineStyle
#include "model/StrokeStyle.h"                      // for parseStyle
#include "util/Color.h"                             // for Color, Colors, Util::rgb_to_GdkRGBA, Util::GdkRGBA_to_rgb
#include "util/GtkUtil.h"                           // for setAccessibleLabel
#include "util/i18n.h"                              // for _, C_
#include "util/raii/GLibGuards.h"                   // for GErrorGuard
#include "util/raii/GObjectSPtr.h"                  // for GObjectSPtr

namespace xoj::shapestyle {

namespace {

constexpr int SWATCH_SIZE = 20;
constexpr int SWATCH_COLUMNS = 5;
constexpr const char* MIXED = "—";

/// In StyleGroup order (the display order). The size is deduced: a group added to the enum fails the assertion.
constexpr const char* GROUP_NAMES[] = {"stroke", "fill",  "width", "lineStyle", "corners",
                                       "path",   "heads", "text",  "opacity",   "order"};
static_assert(std::size(GROUP_NAMES) == STYLE_GROUP_COUNT, "GROUP_NAMES must name every StyleGroup, in order");
/// The overflow masks hold one bit per group
static_assert(STYLE_GROUP_COUNT <= 32, "the overflow and visibility masks are 32 bits");

size_t index(StyleGroup g) { return static_cast<size_t>(g); }

/// The group's title in the "⋯" menu
const char* groupTitle(StyleGroup g) {
    switch (g) {
        case StyleGroup::Stroke:
            return _("Stroke");
        case StyleGroup::Fill:
            return _("Fill");
        case StyleGroup::Width:
            return _("Width");
        case StyleGroup::LineStyle:
            return _("Line style");
        case StyleGroup::Corners:
            return _("Corners");
        case StyleGroup::Path:
            return _("Path");
        case StyleGroup::Heads:
            return _("Heads");
        case StyleGroup::Text:
            return _("Text");
        case StyleGroup::Opacity:
            return _("Opacity");
        case StyleGroup::Order:
            return _("Order");
    }
    return "";
}

int percent(double fraction) { return static_cast<int>(std::lround(fraction * 100.0)); }

std::string percentLabel(int value) {
    // TRANSLATORS: an opacity, e.g. "50 %"
    return FS(_F("{1} %") % value);
}

GtkWidget* caption(const char* text) {
    GtkWidget* l = gtk_label_new(text);
    gtk_widget_add_css_class(l, "caption");
    gtk_widget_add_css_class(l, "dim-label");
    gtk_widget_set_margin_end(l, 2);
    return l;
}

/// The size of the stroke width circles of the Width group
constexpr int SIZE_DOT_PIXELS = 18;

GtkWidget* hbox(int spacing) { return gtk_box_new(GTK_ORIENTATION_HORIZONTAL, spacing); }

int measuredHeight(GtkWidget* w) {
    int nat = 0;
    gtk_widget_measure(w, GTK_ORIENTATION_VERTICAL, -1, nullptr, &nat, nullptr, nullptr);
    return nat;
}

/// The colour a swatch shows. The palette's alpha is not part of the ink.
Color opaque(Color c) {
    c.alpha = 0xff;
    return c;
}

/// One page per displayed value, so a refresh only switches the visible page. All pages take the same width: the row
/// does not shift when a value changes.
GtkStack* newValueStack() {
    GtkStack* stack = GTK_STACK(gtk_stack_new());
    gtk_stack_set_transition_type(stack, GTK_STACK_TRANSITION_TYPE_NONE);
    gtk_stack_set_hhomogeneous(stack, true);
    gtk_stack_set_vhomogeneous(stack, true);
    gtk_stack_set_interpolate_size(stack, false);
    gtk_stack_add_named(stack, gtk_label_new(MIXED), "mixed");
    return stack;
}

const char* headName(ArrowHead h) {
    switch (h) {
        case ArrowHead::None:
            return "none";
        case ArrowHead::Arrow:
            return "arrow";
        case ArrowHead::Triangle:
            return "triangle";
        case ArrowHead::Dot:
            return "dot";
        case ArrowHead::Bar:
            return "bar";
    }
    return "none";
}

const char* headLabel(ArrowHead h) {
    switch (h) {
        case ArrowHead::None:
            return C_("arrow head", "None");
        case ArrowHead::Arrow:
            return C_("arrow head", "Arrow");
        case ArrowHead::Triangle:
            return C_("arrow head", "Triangle");
        case ArrowHead::Dot:
            return C_("arrow head", "Dot");
        case ArrowHead::Bar:
            return C_("arrow head", "Bar");
    }
    return "";
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Helpers owned by the bar
// ---------------------------------------------------------------------------------------------------------------------

struct ShapeStyleBar::Handler {
    ShapeStyleBar* bar;
    std::function<void()> fn;
};

/**
 * One undo step per slider gesture: while the pointer is down only `live` runs (the label follows); the value is
 * committed on release. A value change without a pointer (keyboard step, scroll) commits at once. An uncommitted value
 * is committed when the popover closes, and dropped when the target changes.
 */
struct ShapeStyleBar::Slider {
    ShapeStyleBar* bar = nullptr;
    GtkRange* range = nullptr;
    double step = 1;
    bool pressed = false;
    std::optional<double> pending;
    std::function<void(double)> live;
    std::function<void(double)> commit;

    void flush() {
        if (auto v = pending) {
            pending.reset();
            commit(*v);
        }
    }
    /// Shows a value from the state, unless the user is moving the slider
    void show(double v) {
        if (pressed || pending) {
            return;
        }
        if (gtk_range_get_value(range) != v) {
            gtk_range_set_value(range, v);
        }
    }
};

struct ShapeStyleBar::SwatchGrid {
    ShapeStyleBar* bar = nullptr;
    GtkGrid* grid = nullptr;
    std::function<std::optional<Color>(const State&)> current;
    std::function<void(Color)> picked;
    std::vector<std::pair<GtkWidget*, Color>> swatches;
    /// An optional first swatch (the fill's None) in column 0 of the first row; the palette colours then start in
    /// column 1 on every row, so the columns stay aligned and the lead sticks out on the left.
    GtkWidget* lead = nullptr;
    std::function<bool(const State&)> leadSelected;

    void mark(const State& st) {
        const std::optional<Color> c = current(st);
        for (auto& [w, color]: swatches) {
            setSelected(w, c && opaque(*c) == color);
        }
        if (lead) {
            setSelected(lead, leadSelected && leadSelected(st));
        }
    }

    static void setSelected(GtkWidget* w, bool selected) {
        if (selected) {
            gtk_widget_add_css_class(w, "selected");
        } else {
            gtk_widget_remove_css_class(w, "selected");
        }
    }

    void setLead(GtkWidget* w, std::function<bool(const State&)> selected) {
        lead = w;
        leadSelected = std::move(selected);
        gtk_grid_attach(grid, w, 0, 0, 1, 1);
    }

    /// The swatch buttons carry their colour; their one handler points at the grid, which lives as long as the bar
    void rebuild() {
        for (auto& sw: swatches) {
            gtk_grid_remove(grid, sw.first);
        }
        swatches.clear();
        const Palette& p = bar->palette();
        for (size_t i = 0; i < p.size(); ++i) {
            const Color color = opaque(p.getColorAt(i).getColor());
            GtkWidget* b = gtk_button_new();
            gtk_widget_add_css_class(b, "flat");
            gtk_widget_add_css_class(b, "shape-style-swatch");
            gtk_widget_set_focus_on_click(b, false);
            gtk_button_set_child(GTK_BUTTON(b), ColorIcon::newGtkImage(color, SWATCH_SIZE));
            gtk_widget_set_tooltip_text(b, p.getColorAt(i).getName().c_str());
            xoj::util::gtk::setAccessibleLabel(b, p.getColorAt(i).getName().c_str());
            const int col = static_cast<int>(i % SWATCH_COLUMNS) + (lead ? 1 : 0);
            const int row = static_cast<int>(i / SWATCH_COLUMNS);
            gtk_grid_attach(grid, b, col, row, 1, 1);
            g_object_set_data(G_OBJECT(b), "xoj-swatch-color", GUINT_TO_POINTER(static_cast<uint32_t>(color)));
            g_signal_connect(b, "clicked", G_CALLBACK(+[](GtkWidget* button, gpointer d) {
                                 auto* g = static_cast<SwatchGrid*>(d);
                                 if (!g->bar->syncing && !g->bar->destroying) {
                                     g->picked(Color(static_cast<uint32_t>(GPOINTER_TO_UINT(
                                             g_object_get_data(G_OBJECT(button), "xoj-swatch-color")))));
                                 }
                             }),
                             this);
            swatches.emplace_back(b, color);
        }
        mark(bar->last);
    }
};

void ShapeStyleBar::onClicked(GtkWidget* button, std::function<void()> fn) {
    auto& h = handlers.emplace_back(std::make_unique<Handler>(Handler{this, std::move(fn)}));
    g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkWidget*, gpointer d) {
                         auto* h = static_cast<Handler*>(d);
                         if (!h->bar->syncing && !h->bar->destroying) {
                             h->fn();
                         }
                     }),
                     h.get());
}

void ShapeStyleBar::onToggledOn(GtkWidget* toggle, std::function<void()> fn) {
    auto& h = handlers.emplace_back(std::make_unique<Handler>(Handler{this, std::move(fn)}));
    g_signal_connect(toggle, "toggled", G_CALLBACK(+[](GtkToggleButton* b, gpointer d) {
                         auto* h = static_cast<Handler*>(d);
                         if (gtk_toggle_button_get_active(b) && !h->bar->syncing && !h->bar->destroying) {
                             h->fn();
                         }
                     }),
                     h.get());
}

void ShapeStyleBar::apply(const ShapeStyleEdit& edit) {
    if (last.mode != RowMode::Hidden) {
        source->apply(edit);
    }
}

GtkWidget* ShapeStyleBar::newMenuButton(GtkWidget* content, const char* tooltip, GtkWidget** popoverOut) {
    GtkWidget* button = gtk_menu_button_new();
    gtk_widget_set_tooltip_text(button, tooltip);
    xoj::util::gtk::setAccessibleLabel(button, tooltip);
    gtk_widget_set_focus_on_click(button, false);
    gtk_menu_button_set_always_show_arrow(GTK_MENU_BUTTON(button), true);
    GtkWidget* popover = gtk_popover_new();
    gtk_widget_add_css_class(popover, "shape-style-popover");
    gtk_popover_set_child(GTK_POPOVER(popover), content);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), popover);
    popovers.push_back(GTK_POPOVER(popover));
    if (popoverOut) {
        *popoverOut = popover;
    }
    return button;
}

auto ShapeStyleBar::newSlider(double max, double step, std::function<void(double)> live,
                              std::function<void(double)> commit) -> Slider* {
    auto& s = sliders.emplace_back(std::make_unique<Slider>());
    s->bar = this;
    s->step = step;
    s->live = std::move(live);
    s->commit = std::move(commit);
    GtkWidget* scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, max, step);
    s->range = GTK_RANGE(scale);
    gtk_scale_set_draw_value(GTK_SCALE(scale), false);
    gtk_range_set_round_digits(s->range, 0);
    gtk_range_set_increments(s->range, step, step);
    gtk_widget_set_size_request(scale, 180, -1);
    for (double v = 0; v <= max + 0.5; v += 50) {
        gtk_scale_add_mark(GTK_SCALE(scale), v, GTK_POS_BOTTOM, nullptr);
    }

    g_signal_connect(scale, "value-changed", G_CALLBACK(+[](GtkRange* r, gpointer d) {
                         auto* s = static_cast<Slider*>(d);
                         // A value shown from the state is exact (e.g. 37 %): only the user's values snap
                         if (s->bar->syncing || s->bar->destroying) {
                             return;
                         }
                         const double v = gtk_range_get_value(r);
                         // Pointer positions fall between the steps: snap (this signal is emitted again)
                         if (const double snapped = std::round(v / s->step) * s->step; snapped != v) {
                             gtk_range_set_value(r, snapped);
                             return;
                         }
                         s->pending = v;
                         s->live(*s->pending);
                         if (!s->pressed) {
                             s->flush();
                         }
                     }),
                     s.get());

    // The press must be seen before the range moves its value: capture phase, and never claim the event
    GtkEventController* legacy = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(legacy, GTK_PHASE_CAPTURE);
    g_signal_connect(legacy, "event", G_CALLBACK(+[](GtkEventControllerLegacy*, GdkEvent* e, gpointer d) -> gboolean {
                         auto* s = static_cast<Slider*>(d);
                         if (s->bar->destroying) {
                             return false;
                         }
                         switch (gdk_event_get_event_type(e)) {
                             case GDK_BUTTON_PRESS:
                             case GDK_TOUCH_BEGIN:
                                 s->pressed = true;
                                 break;
                             case GDK_BUTTON_RELEASE:
                             case GDK_TOUCH_END:
                             case GDK_TOUCH_CANCEL:
                                 s->pressed = false;
                                 s->flush();
                                 break;
                             default:
                                 break;
                         }
                         return false;
                     }),
                     s.get());
    gtk_widget_add_controller(scale, legacy);
    return s.get();
}

auto ShapeStyleBar::newSwatchGrid(std::function<std::optional<Color>(const State&)> current,
                                  std::function<void(Color)> picked) -> SwatchGrid* {
    auto& g = swatchGrids.emplace_back(std::make_unique<SwatchGrid>());
    g->bar = this;
    g->grid = GTK_GRID(gtk_grid_new());
    gtk_grid_set_row_spacing(g->grid, 2);
    gtk_grid_set_column_spacing(g->grid, 2);
    // The popover is as wide as its widest row (the opacity slider); keep the swatches centred under it
    gtk_widget_set_halign(GTK_WIDGET(g->grid), GTK_ALIGN_CENTER);
    g->current = std::move(current);
    g->picked = std::move(picked);
    syncers.emplace_back([grid = g.get()](const State& st) { grid->mark(st); });
    return g.get();
}

// ---------------------------------------------------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------------------------------------------------

ShapeStyleBar::ShapeStyleBar(GtkRevealer* revealer, GtkBox* slot, ShapeStyleSource* source, PaletteGetter palette):
        revealer(revealer), slot(slot), source(source), palette(std::move(palette)) {
    GtkWidget* r = xoj_style_row_box_new();
    row.reset(r, xoj::util::ref);
    gtk_widget_set_name(r, "shapeStyleRow");
    gtk_widget_add_css_class(r, "shape-style-row");
    gtk_widget_add_css_class(r, "toolbar");
    gtk_widget_set_hexpand(r, true);
    gtk_widget_set_halign(r, GTK_ALIGN_CENTER);

    for (size_t i = 0; i < groups.size(); ++i) {
        groups[i] = buildGroup(static_cast<StyleGroup>(i), Placement::Row);
        xoj_style_row_box_append_group(XOJ_STYLE_ROW_BOX(r), groups[i]);
    }

    // What does not fit goes into "⋯": the same groups again, one entry each
    more = gtk_menu_button_new();
    gtk_widget_set_name(more, "shapeStyleMore");
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(more), "view-more-horizontal-symbolic");
    gtk_widget_set_tooltip_text(more, _("More style options"));
    gtk_widget_set_focus_on_click(more, false);
    gtk_widget_set_valign(more, GTK_ALIGN_CENTER);
    GtkWidget* menu = gtk_popover_new();
    gtk_widget_add_css_class(menu, "shape-style-popover");
    gtk_widget_add_css_class(menu, "shape-style-menu");
    gtk_popover_set_child(GTK_POPOVER(menu), buildMenu());
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(more), menu);
    popovers.push_back(GTK_POPOVER(menu));
    xoj_style_row_box_set_more(XOJ_STYLE_ROW_BOX(r), more);
    xoj_style_row_box_set_overflow_callback(XOJ_STYLE_ROW_BOX(r),
                                            [this](uint32_t overflow) { updateMenuRows(overflow); });
    gtk_box_append(slot, r);

    colorDialogCancellable.reset(g_cancellable_new(), xoj::util::adopt);
    source->setStateListener([this]() { refresh(); });
    refresh();
}

ShapeStyleBar::~ShapeStyleBar() {
    source->setStateListener({});
    destroying = true;
    alive.invalidate();
    g_cancellable_cancel(colorDialogCancellable.get());
    for (GtkPopover* p: popovers) {
        gtk_popover_popdown(p);
    }
    // The widgets may outlive the bar (the window is destroyed later): take them out now, while the handlers' data is
    // still valid, and leave no handler that could reach it afterwards
    if (gtk_widget_get_parent(row.get()) == GTK_WIDGET(slot)) {
        gtk_box_remove(slot, row.get());
    }
    // Finalize the widgets now, before the members their handlers point to (syncers, sliders, grids) are destroyed
    row.reset();
    groups.fill(nullptr);
    menuRows.fill(nullptr);
    more = nullptr;
    popovers.clear();
    gtk_revealer_set_reveal_child(revealer, false);
    gtk_widget_set_visible(GTK_WIDGET(revealer), false);
}

void ShapeStyleBar::setAllowed(bool allowed) {
    if (this->allowed != allowed) {
        this->allowed = allowed;
        refresh();
    }
}

void ShapeStyleBar::setFocusCanvasCallback(std::function<void()> callback) { focusCanvas = std::move(callback); }

bool ShapeStyleBar::focusIsInRow() const {
    GtkRoot* root = gtk_widget_get_root(GTK_WIDGET(revealer));
    GtkWidget* focus = root ? gtk_root_get_focus(root) : nullptr;
    // The popovers are children of their buttons, so they count as well
    return focus && (focus == GTK_WIDGET(revealer) || gtk_widget_is_ancestor(focus, GTK_WIDGET(revealer)));
}

void ShapeStyleBar::setTopInsetListener(std::function<void(int)> listener) { topInsetListener = std::move(listener); }

GtkWidget* ShapeStyleBar::groupWidget(StyleGroup group) const { return groups[index(group)]; }

GtkWidget* ShapeStyleBar::menuGroupWidget(StyleGroup group) const { return menuRows[index(group)]; }

GtkWidget* ShapeStyleBar::moreButton() const { return more; }

void ShapeStyleBar::addCaption(GtkWidget* box, const char* text) {
    if (building == Placement::Row) {
        gtk_box_append(GTK_BOX(box), caption(text));
    }
}

GtkWidget* ShapeStyleBar::buildMenu() {
    GtkWidget* list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    // The titles take one column
    GtkSizeGroup* titles = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
    for (size_t i = 0; i < menuRows.size(); ++i) {
        const auto group = static_cast<StyleGroup>(i);
        GtkWidget* entry = hbox(12);
        gtk_widget_add_css_class(entry, "shape-style-menu-entry");
        GtkWidget* title = gtk_label_new(groupTitle(group));
        gtk_widget_add_css_class(title, "dim-label");
        gtk_label_set_xalign(GTK_LABEL(title), 0);
        gtk_size_group_add_widget(titles, title);
        gtk_box_append(GTK_BOX(entry), title);
        GtkWidget* controls = buildGroup(group, Placement::Menu);
        gtk_widget_set_halign(controls, GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(entry), controls);
        if (group == StyleGroup::Heads) {
            // The Shape tool has one head style
            syncers.emplace_back([title](const State& st) {
                gtk_label_set_text(GTK_LABEL(title), st.mode == RowMode::Tool ? _("Head") : _("Heads"));
            });
        }
        // Shown by updateMenuRows() while the group applies but does not fit in the row
        gtk_widget_set_visible(entry, false);
        menuRows[i] = entry;
        gtk_box_append(GTK_BOX(list), entry);
    }
    g_object_unref(titles);  // the labels keep it
    return list;
}

void ShapeStyleBar::updateMenuRows(uint32_t overflow) {
    for (size_t i = 0; i < menuRows.size(); ++i) {
        const bool on = (overflow >> i) & 1u;
        if (gtk_widget_get_visible(menuRows[i]) != on) {
            gtk_widget_set_visible(menuRows[i], on);
        }
    }
}

GtkWidget* ShapeStyleBar::buildGroup(StyleGroup group, Placement placement) {
    building = placement;
    GtkWidget* w = nullptr;
    switch (group) {
        case StyleGroup::Stroke:
            w = buildStroke();
            break;
        case StyleGroup::Fill:
            w = buildFill();
            break;
        case StyleGroup::Width:
            w = buildWidth();
            break;
        case StyleGroup::LineStyle:
            w = buildLineStyle();
            break;
        case StyleGroup::Corners:
            w = buildCorners();
            break;
        case StyleGroup::Path:
            w = buildPath();
            break;
        case StyleGroup::Heads:
            w = buildHeads();
            break;
        case StyleGroup::Text:
            w = buildText();
            break;
        case StyleGroup::Opacity:
            w = buildOpacity();
            break;
        case StyleGroup::Order:
            w = buildOrder();
            break;
    }
    const char* prefix = placement == Placement::Row ? "shapeStyleGroup-" : "shapeStyleMenuGroup-";
    gtk_widget_set_name(w, (std::string(prefix) + GROUP_NAMES[index(group)]).c_str());
    gtk_widget_add_css_class(w, "shape-style-group");
    gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
    building = Placement::Row;
    return w;
}

// ---------------------------------------------------------------------------------------------------------------------
// Refresh
// ---------------------------------------------------------------------------------------------------------------------

void ShapeStyleBar::refresh() {
    if (destroying) {
        return;
    }
    State st = source->state();
    const bool targetChanged = st.mode != last.mode || st.targetKey != last.targetKey;
    if (targetChanged) {
        // Never apply a value meant for the old target to the new one
        for (auto& s: sliders) {
            s->pending.reset();
            s->pressed = false;
        }
    }
    last = st;
    if (st.mode == RowMode::Tool && st.toolFillAlpha) {
        // A fill turned on from None takes the opacity the tool stores
        fillAlpha = *st.toolFillAlpha;
    }

    const bool shown = st.mode != RowMode::Hidden && allowed;
    // Hiding the widget that holds the keyboard focus leaves the window without one, and the tool keys stop working
    // until a click on the canvas: hand the focus to the canvas first (and again once hidden, a closing popover may
    // give the focus back to its button meanwhile)
    const bool focusInRow = !shown && focusIsInRow();
    if (focusInRow && focusCanvas) {
        focusCanvas();
    }

    syncing = true;
    if (targetChanged) {
        for (GtkPopover* p: popovers) {
            if (gtk_widget_get_visible(GTK_WIDGET(p))) {
                gtk_popover_popdown(p);
            }
        }
    }

    if (gtk_revealer_get_reveal_child(revealer) != shown) {
        gtk_revealer_set_reveal_child(revealer, shown);
    }
    // Without a transition a hidden revealer keeps its size, and AdwToolbarView tightens the bars while it is visible:
    // hide it altogether
    if (gtk_widget_get_visible(GTK_WIDGET(revealer)) != shown) {
        gtk_widget_set_visible(GTK_WIDGET(revealer), shown);
    }
    if (focusInRow && focusCanvas) {
        focusCanvas();
    }
    if (shown) {
        // The row lays out the visible groups that fit, and tells which go to the "⋯" menu (updateMenuRows)
        const std::vector<StyleGroup> visible = visibleGroups(st.mode, st.summary);
        uint32_t visibleMask = 0;
        for (size_t i = 0; i < groups.size(); ++i) {
            const bool on = std::find(visible.begin(), visible.end(), static_cast<StyleGroup>(i)) != visible.end();
            if (gtk_widget_get_visible(groups[i]) != on) {
                gtk_widget_set_visible(groups[i], on);
            }
            visibleMask |= on ? 1u << i : 0u;
        }
        // Until the next allocation, the menu keeps the groups that did not fit last time, if they still apply (a
        // group hidden and shown again between two allocations does not change the row's overflow)
        updateMenuRows(xoj_style_row_box_get_overflow(XOJ_STYLE_ROW_BOX(row.get())) & visibleMask);
        for (auto& sync: syncers) {
            sync(st);
        }
    }
    syncing = false;

    // The canvas keeps the page in place while the row takes or gives back its height
    const int inset = shown ? std::max(1, measuredHeight(GTK_WIDGET(revealer))) : 0;
    if ((inset > 0) != (reportedInset > 0)) {
        const int delta = shown ? inset : -reportedInset;
        reportedInset = shown ? inset : 0;
        if (topInsetListener) {
            topInsetListener(delta);
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Groups
// ---------------------------------------------------------------------------------------------------------------------

GtkWidget* ShapeStyleBar::newColorButton(const char* tooltip, std::function<std::optional<Color>(const State&)> current,
                                         std::function<ShapeStyleEdit(Color)> edit) {
    GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    SwatchGrid* grid = newSwatchGrid(current, nullptr);
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(grid->grid));
    GtkWidget* custom = gtk_button_new_with_label(_("Custom…"));
    gtk_widget_add_css_class(custom, "flat");
    gtk_widget_add_css_class(custom, "shape-style-item");
    gtk_widget_set_tooltip_text(custom, _("Pick any colour"));
    gtk_box_append(GTK_BOX(content), custom);

    GtkStack* value = newValueStack();
    GtkWidget* popover = nullptr;
    GtkWidget* button = newMenuButton(content, tooltip, &popover);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(button), GTK_WIDGET(value));

    grid->picked = [this, popover, edit](Color c) {
        gtk_popover_popdown(GTK_POPOVER(popover));
        apply(edit(c));
    };
    onClicked(custom, [this, popover, button, current, edit]() {
        gtk_popover_popdown(GTK_POPOVER(popover));
        chooseCustomColor(button, current(last), edit);
    });
    g_signal_connect(popover, "show",
                     G_CALLBACK(+[](GtkWidget*, gpointer d) { static_cast<SwatchGrid*>(d)->rebuild(); }), grid);

    // The dot shows the colour; it is recreated only when the colour changes
    auto shownColor = std::make_shared<std::optional<Color>>();
    syncers.emplace_back([value, shownColor, current](const State& st) {
        const std::optional<Color> c = current(st);
        if (!c) {
            gtk_stack_set_visible_child_name(value, "mixed");
            return;
        }
        if (*shownColor != c) {
            *shownColor = c;
            if (GtkWidget* old = gtk_stack_get_child_by_name(value, "dot")) {
                gtk_stack_remove(value, old);
            }
            gtk_stack_add_named(value, ColorIcon::newGtkImage(opaque(*c), 18), "dot");
        }
        gtk_stack_set_visible_child_name(value, "dot");
    });
    return button;
}

GtkWidget* ShapeStyleBar::buildStroke() {
    GtkWidget* group = hbox(4);
    addCaption(group, _("Stroke"));
    gtk_box_append(GTK_BOX(group), newColorButton(
                                           _("Stroke colour"), [](const State& st) { return st.summary.color; },
                                           [](Color c) { return ShapeStyleEdit{.color = c}; }));
    return group;
}

GtkWidget* ShapeStyleBar::buildFill() {
    GtkWidget* group = hbox(4);
    addCaption(group, _("Fill"));

    GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    SwatchGrid* grid = newSwatchGrid(
            [](const State& st) -> std::optional<Color> {
                return st.summary.fill && *st.summary.fill ? std::optional<Color>(**st.summary.fill) : std::nullopt;
            },
            nullptr);
    // No fill is the first swatch, ahead of the palette colours
    GtkWidget* none = gtk_button_new();
    gtk_widget_set_name(none, "shapeStyleNoFill");
    gtk_widget_add_css_class(none, "flat");
    gtk_widget_add_css_class(none, "shape-style-swatch");
    gtk_widget_set_focus_on_click(none, false);
    gtk_button_set_child(GTK_BUTTON(none), preview::newNoFill(SWATCH_SIZE));
    gtk_widget_set_tooltip_text(none, _("No fill"));
    xoj::util::gtk::setAccessibleLabel(none, _("No fill"));
    grid->setLead(none, [](const State& st) { return st.summary.fill && !*st.summary.fill; });
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(grid->grid));

    GtkWidget* opacityRow = hbox(6);
    gtk_box_append(GTK_BOX(opacityRow), caption(_("Opacity")));
    GtkWidget* opacityValue = gtk_label_new("");
    gtk_widget_add_css_class(opacityValue, "numeric");
    gtk_label_set_width_chars(GTK_LABEL(opacityValue), 5);
    gtk_label_set_xalign(GTK_LABEL(opacityValue), 1);

    GtkStack* value = newValueStack();
    GtkWidget* valueLabel = gtk_label_new("");
    gtk_widget_add_css_class(valueLabel, "numeric");
    gtk_label_set_width_chars(GTK_LABEL(valueLabel), 5);
    {
        GtkWidget* b = hbox(6);
        gtk_box_append(GTK_BOX(b), preview::newNoFill());
        gtk_box_append(GTK_BOX(b), gtk_label_new(C_("fill", "None")));
        gtk_stack_add_named(value, b, "none");
    }
    GtkWidget* colorBox = hbox(6);
    gtk_box_append(GTK_BOX(colorBox), valueLabel);
    gtk_stack_add_named(value, colorBox, "color");

    Slider* slider = newSlider(
            100, 10,
            [opacityValue, valueLabel](double v) {
                const std::string text = percentLabel(static_cast<int>(std::lround(v)));
                gtk_label_set_text(GTK_LABEL(opacityValue), text.c_str());
                gtk_label_set_text(GTK_LABEL(valueLabel), text.c_str());
            },
            [this](double v) {
                fillAlpha = static_cast<int>(std::lround(v * 255.0 / 100.0));
                // Only the opacity: the fill keeps its colour (a fill in the tool colour keeps following it). Without
                // a fill the Shape tool still stores it, for the next fill; for selected shapes it waits in fillAlpha.
                const auto& fill = last.summary.fill;
                if (last.mode == RowMode::Tool || (fill && *fill)) {
                    apply(ShapeStyleEdit{.fillAlpha = static_cast<uint8_t>(fillAlpha)});
                }
            });
    GtkWidget* scale = GTK_WIDGET(slider->range);
    gtk_widget_set_hexpand(scale, true);
    gtk_widget_set_tooltip_text(scale, _("Fill opacity"));
    gtk_box_append(GTK_BOX(opacityRow), scale);
    gtk_box_append(GTK_BOX(opacityRow), opacityValue);
    gtk_box_append(GTK_BOX(content), opacityRow);

    GtkWidget* popover = nullptr;
    GtkWidget* button = newMenuButton(content, _("Fill"), &popover);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(button), GTK_WIDGET(value));
    gtk_box_append(GTK_BOX(group), button);

    onClicked(none, [this, popover, slider]() {
        // An opacity not committed yet is only kept for a later fill: removing the fill stays one undo step (closing
        // the popover would otherwise commit it first)
        std::optional<ShapeStyleEdit> keepOpacity;
        if (slider->pending) {
            fillAlpha = static_cast<int>(std::lround(*slider->pending * 255.0 / 100.0));
            slider->pending.reset();
            if (last.mode == RowMode::Tool) {
                // The tool has no undo history: keep the opacity for the next fill
                keepOpacity = ShapeStyleEdit{.fillAlpha = static_cast<uint8_t>(fillAlpha)};
            }
        }
        slider->pressed = false;
        gtk_popover_popdown(GTK_POPOVER(popover));
        if (keepOpacity) {
            apply(*keepOpacity);
        }
        apply(ShapeStyleEdit{.fill = std::optional<Color>()});
    });
    grid->picked = [this, slider](Color c) {
        // A fill turned on from None takes the slider's opacity; an existing fill keeps its own
        slider->flush();
        const auto& fill = last.summary.fill;
        c.alpha = fill && *fill ? (*fill)->alpha : static_cast<uint8_t>(fillAlpha);
        apply(ShapeStyleEdit{.fill = std::optional<Color>(c)});
    };
    g_signal_connect(popover, "show",
                     G_CALLBACK(+[](GtkWidget*, gpointer d) { static_cast<SwatchGrid*>(d)->rebuild(); }), grid);
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkPopover*, gpointer d) {
                         auto* s = static_cast<Slider*>(d);
                         if (!s->bar->destroying) {
                             s->pressed = false;
                             s->flush();
                         }
                     }),
                     slider);

    auto shownColor = std::make_shared<std::optional<Color>>();
    syncers.emplace_back([this, value, colorBox, valueLabel, opacityValue, slider, shownColor](const State& st) {
        const auto& fill = st.summary.fill;
        // The slider edits the opacity of one fill colour: not of fills that differ
        gtk_widget_set_sensitive(GTK_WIDGET(slider->range), fill.has_value());
        if (!fill) {
            gtk_stack_set_visible_child_name(value, "mixed");
            return;
        }
        int alpha = fillAlpha;
        if (*fill) {
            alpha = (*fill)->alpha;
            const Color c = opaque(**fill);
            if (*shownColor != c) {
                *shownColor = c;
                if (GtkWidget* old = gtk_widget_get_first_child(colorBox); old && old != valueLabel) {
                    gtk_box_remove(GTK_BOX(colorBox), old);
                }
                gtk_box_prepend(GTK_BOX(colorBox), ColorIcon::newGtkImage(c, 18));
            }
            gtk_stack_set_visible_child_name(value, "color");
        } else {
            gtk_stack_set_visible_child_name(value, "none");
        }
        if (!slider->pressed && !slider->pending) {
            const int pct = static_cast<int>(std::lround(alpha * 100.0 / 255.0));
            const std::string text = percentLabel(pct);
            gtk_label_set_text(GTK_LABEL(opacityValue), text.c_str());
            gtk_label_set_text(GTK_LABEL(valueLabel), text.c_str());
            slider->show(pct);
        }
    });
    return group;
}

GtkWidget* ShapeStyleBar::buildToggles(std::vector<ToggleSpec> specs) {
    GtkWidget* box = hbox(0);
    gtk_widget_add_css_class(box, "linked");
    GtkToggleButton* first = nullptr;
    auto buttons = std::make_shared<std::vector<std::pair<GtkToggleButton*, std::function<bool(const State&)>>>>();
    for (auto& spec: specs) {
        GtkWidget* b = gtk_toggle_button_new();
        gtk_button_set_child(GTK_BUTTON(b), spec.content);
        gtk_widget_set_tooltip_text(b, spec.tooltip);
        xoj::util::gtk::setAccessibleLabel(b, spec.tooltip);
        gtk_widget_set_focus_on_click(b, false);
        if (first) {
            gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(b), first);
        } else {
            first = GTK_TOGGLE_BUTTON(b);
        }
        gtk_box_append(GTK_BOX(box), b);
        onToggledOn(b, [this, edit = spec.edit]() { apply(edit(last)); });
        buttons->emplace_back(GTK_TOGGLE_BUTTON(b), std::move(spec.isOn));
    }
    syncers.emplace_back([buttons](const State& st) {
        GtkToggleButton* on = nullptr;
        for (auto& [b, isOn]: *buttons) {
            if (!on && isOn(st)) {
                on = b;
            }
        }
        for (auto& [b, isOn]: *buttons) {
            if (b != on && gtk_toggle_button_get_active(b)) {
                gtk_toggle_button_set_active(b, false);
            }
        }
        if (on && !gtk_toggle_button_get_active(on)) {
            gtk_toggle_button_set_active(on, true);
        }
    });
    return box;
}

GtkWidget* ShapeStyleBar::buildWidth() {
    GtkWidget* group = hbox(4);
    addCaption(group, _("Width"));
    // The same circles as the header's size popover, one per tool size of the Shape tool
    auto spec = [](ToolSize size) {
        return ToggleSpec{xoj::toolbar::newSizeDot(size, SIZE_DOT_PIXELS), xoj::toolbar::toolSizeName(size),
                          [size](const State& st) {
                              return st.summary.width && matchToolSize(*st.summary.width, st.widthPresets) == size;
                          },
                          [size](const State& st) {
                              return ShapeStyleEdit{.width = st.widthPresets[static_cast<size_t>(size)]};
                          }};
    };
    std::vector<ToggleSpec> specs;
    for (int i = TOOL_SIZE_VERY_FINE; i <= TOOL_SIZE_VERY_THICK; ++i) {
        specs.push_back(spec(static_cast<ToolSize>(i)));
    }
    gtk_box_append(GTK_BOX(group), buildToggles(std::move(specs)));
    return group;
}

GtkWidget* ShapeStyleBar::buildLineStyle() {
    auto spec = [](const char* style, const char* icon, const char* tooltip) {
        LineStyle ls = StrokeStyle::parseStyle(style);
        return ToggleSpec{gtk_image_new_from_icon_name(icon), tooltip,
                          [ls](const State& st) { return st.summary.lineStyle && *st.summary.lineStyle == ls; },
                          [ls](const State&) { return ShapeStyleEdit{.lineStyle = ls}; }};
    };
    std::vector<ToggleSpec> specs;
    specs.push_back(spec("plain", "xopp-line-style-plain", _("Solid")));
    specs.push_back(spec("dash", "xopp-line-style-dash", _("Dashed")));
    specs.push_back(spec("dot", "xopp-line-style-dot", _("Dotted")));
    GtkWidget* group = hbox(4);
    gtk_box_append(GTK_BOX(group), buildToggles(std::move(specs)));
    return group;
}

GtkWidget* ShapeStyleBar::buildCorners() {
    auto spec = [](ShapeCorners c, const char* tooltip) {
        return ToggleSpec{preview::newCorners(c), tooltip,
                          [c](const State& st) { return st.summary.corners && *st.summary.corners == c; },
                          [c](const State&) { return ShapeStyleEdit{.corners = c}; }};
    };
    std::vector<ToggleSpec> specs;
    specs.push_back(spec(ShapeCorners::Sharp, _("Sharp corners")));
    specs.push_back(spec(ShapeCorners::Round, _("Round corners")));
    GtkWidget* group = hbox(4);
    gtk_box_append(GTK_BOX(group), buildToggles(std::move(specs)));
    return group;
}

GtkWidget* ShapeStyleBar::buildPath() {
    auto spec = [](PathMode m, const char* tooltip) {
        return ToggleSpec{preview::newPathMode(m), tooltip,
                          [m](const State& st) { return st.summary.pathMode && *st.summary.pathMode == m; },
                          [m](const State&) { return ShapeStyleEdit{.pathMode = m}; }};
    };
    std::vector<ToggleSpec> specs;
    specs.push_back(spec(PathMode::Sharp, _("Sharp path")));
    specs.push_back(spec(PathMode::Curved, _("Curved path")));
    GtkWidget* group = hbox(4);
    gtk_box_append(GTK_BOX(group), buildToggles(std::move(specs)));
    return group;
}

GtkWidget* ShapeStyleBar::buildHeads() {
    GtkWidget* group = hbox(4);

    // One menu button: its value shows the current head, its popover lists `choices`
    auto headButton = [this](const char* tooltip, bool atStart, std::vector<ArrowHead> choices,
                             std::function<ShapeStyleEdit(ArrowHead)> edit, GtkStack** valueOut) {
        GtkWidget* list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkStack* value = newValueStack();
        for (ArrowHead h: {ArrowHead::None, ArrowHead::Arrow, ArrowHead::Triangle, ArrowHead::Dot, ArrowHead::Bar}) {
            gtk_stack_add_named(value, preview::newHead(h, atStart), headName(h));
        }
        GtkWidget* popover = nullptr;
        GtkWidget* button = newMenuButton(list, tooltip, &popover);
        gtk_menu_button_set_child(GTK_MENU_BUTTON(button), GTK_WIDGET(value));
        for (ArrowHead h: choices) {
            GtkWidget* item = gtk_button_new();
            gtk_widget_add_css_class(item, "flat");
            gtk_widget_add_css_class(item, "shape-style-item");
            gtk_widget_set_focus_on_click(item, false);
            GtkWidget* b = hbox(10);
            gtk_box_append(GTK_BOX(b), preview::newHead(h, atStart));
            GtkWidget* l = gtk_label_new(headLabel(h));
            gtk_label_set_xalign(GTK_LABEL(l), 0);
            gtk_box_append(GTK_BOX(b), l);
            gtk_button_set_child(GTK_BUTTON(item), b);
            gtk_box_append(GTK_BOX(list), item);
            onClicked(item, [this, popover, h, edit]() {
                gtk_popover_popdown(GTK_POPOVER(popover));
                apply(edit(h));
            });
        }
        *valueOut = value;
        return button;
    };
    const std::vector<ArrowHead> all = {ArrowHead::None, ArrowHead::Arrow, ArrowHead::Triangle, ArrowHead::Dot,
                                        ArrowHead::Bar};

    GtkWidget* selectionBox = hbox(4);
    addCaption(selectionBox, _("Heads"));
    GtkStack* startValue = nullptr;
    GtkStack* endValue = nullptr;
    gtk_box_append(GTK_BOX(selectionBox),
                   headButton(
                           _("Start head"), true, all, [](ArrowHead h) { return ShapeStyleEdit{.startHead = h}; },
                           &startValue));
    gtk_box_append(
            GTK_BOX(selectionBox),
            headButton(_("End head"), false, all, [](ArrowHead h) { return ShapeStyleEdit{.endHead = h}; }, &endValue));
    gtk_box_append(GTK_BOX(group), selectionBox);

    // The Shape tool has one head style, drawn wherever its kind has a head
    GtkWidget* toolBox = hbox(4);
    addCaption(toolBox, _("Head"));
    GtkStack* toolValue = nullptr;
    gtk_box_append(GTK_BOX(toolBox), headButton(
                                             _("Arrow head"), false, {all.begin() + 1, all.end()},
                                             [](ArrowHead h) { return ShapeStyleEdit{.endHead = h}; }, &toolValue));
    gtk_box_append(GTK_BOX(group), toolBox);

    syncers.emplace_back([selectionBox, toolBox, startValue, endValue, toolValue](const State& st) {
        const bool tool = st.mode == RowMode::Tool;
        gtk_widget_set_visible(selectionBox, !tool);
        gtk_widget_set_visible(toolBox, tool);
        auto show = [](GtkStack* stack, const std::optional<ArrowHead>& h) {
            gtk_stack_set_visible_child_name(stack, h ? headName(*h) : "mixed");
        };
        show(startValue, st.summary.startHead);
        show(endValue, st.summary.endHead);
        show(toolValue, st.toolHeadStyle);
    });
    return group;
}

GtkWidget* ShapeStyleBar::buildText() {
    // The label's text: its size and colour for every shape; closed shapes add the alignment (a linear shape's label
    // is always centred)
    GtkWidget* group = hbox(4);
    addCaption(group, _("Text"));

    // The size: a menu of the common font sizes, the ones the size shortcuts step through
    GtkWidget* sizeList = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(sizeList), 2);
    gtk_grid_set_column_spacing(GTK_GRID(sizeList), 2);
    gtk_widget_set_halign(sizeList, GTK_ALIGN_CENTER);
    GtkWidget* sizePopover = nullptr;
    GtkWidget* sizeButton = newMenuButton(sizeList, _("Text size"), &sizePopover);
    gtk_widget_set_name(sizeButton, "shapeStyleTextSize");
    GtkWidget* sizeValue = gtk_label_new("");
    gtk_widget_add_css_class(sizeValue, "numeric");
    gtk_label_set_width_chars(GTK_LABEL(sizeValue), 3);
    gtk_label_set_xalign(GTK_LABEL(sizeValue), 1);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(sizeButton), sizeValue);
    gtk_box_append(GTK_BOX(group), sizeButton);

    auto items = std::make_shared<std::vector<std::pair<GtkWidget*, int>>>();
    constexpr int SIZE_COLUMNS = 4;
    int position = 0;
    for (const int size: xoj::font::FONT_SIZE_STEPS) {
        GtkWidget* item = gtk_button_new_with_label(std::to_string(size).c_str());
        gtk_widget_add_css_class(item, "flat");
        gtk_widget_add_css_class(item, "shape-style-item");
        gtk_widget_set_focus_on_click(item, false);
        const std::string name = FS(_F("{1} pt") % size);
        gtk_widget_set_tooltip_text(item, name.c_str());
        xoj::util::gtk::setAccessibleLabel(item, name.c_str());
        gtk_grid_attach(GTK_GRID(sizeList), item, position % SIZE_COLUMNS, position / SIZE_COLUMNS, 1, 1);
        ++position;
        onClicked(item, [this, sizePopover, size]() {
            gtk_popover_popdown(GTK_POPOVER(sizePopover));
            apply(ShapeStyleEdit{.labelSize = static_cast<double>(size)});
        });
        items->emplace_back(item, size);
    }

    // The alignment (closed shapes)
    auto align = [](TextAlignment::Value a, const char* icon, const char* tooltip) {
        return ToggleSpec{gtk_image_new_from_icon_name(icon), tooltip,
                          [a](const State& st) { return st.summary.labelAlignment && *st.summary.labelAlignment == a; },
                          [a](const State&) { return ShapeStyleEdit{.labelAlignment = a}; }};
    };
    std::vector<ToggleSpec> alignments;
    alignments.push_back(align(TextAlignment::LEFT, "format-justify-left", _("Align text to the left")));
    alignments.push_back(align(TextAlignment::CENTER, "format-justify-center", _("Center text")));
    alignments.push_back(align(TextAlignment::RIGHT, "format-justify-right", _("Align text to the right")));
    GtkWidget* alignBox = buildToggles(std::move(alignments));
    gtk_widget_set_name(alignBox, "shapeStyleTextAlignment");
    gtk_box_append(GTK_BOX(group), alignBox);

    // The colour: the same swatches as the stroke, but the label has a colour of its own
    GtkWidget* colorButton = newColorButton(
            _("Text colour"), [](const State& st) { return st.summary.labelColor; },
            [](Color c) { return ShapeStyleEdit{.labelColor = c}; });
    gtk_widget_set_name(colorButton, "shapeStyleTextColor");
    gtk_box_append(GTK_BOX(group), colorButton);

    syncers.emplace_back([sizeValue, items, alignBox](const State& st) {
        gtk_widget_set_visible(alignBox, st.summary.allClosed);
        const std::optional<double>& size = st.summary.labelSize;
        if (size) {
            gchar* text = g_strdup_printf("%g", *size);
            gtk_label_set_text(GTK_LABEL(sizeValue), text);
            g_free(text);
        } else {
            gtk_label_set_text(GTK_LABEL(sizeValue), MIXED);
        }
        for (auto& [item, value]: *items) {
            SwatchGrid::setSelected(item, size && std::abs(*size - value) < 1e-6);
        }
    });
    return group;
}

GtkWidget* ShapeStyleBar::buildOpacity() {
    GtkWidget* group = hbox(4);
    addCaption(group, _("Opacity"));

    GtkWidget* label = gtk_label_new("");
    gtk_widget_add_css_class(label, "numeric");
    gtk_label_set_width_chars(GTK_LABEL(label), 5);

    GtkWidget* content = hbox(6);
    Slider* slider = newSlider(
            100, 10,
            [label](double v) {
                gtk_label_set_text(GTK_LABEL(label), percentLabel(static_cast<int>(std::lround(v))).c_str());
            },
            [this](double v) { apply(ShapeStyleEdit{.opacity = v / 100.0}); });
    gtk_widget_set_tooltip_text(GTK_WIDGET(slider->range), _("Opacity"));
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(slider->range));

    GtkWidget* popover = nullptr;
    GtkWidget* button = newMenuButton(content, _("Opacity"), &popover);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(button), label);
    gtk_box_append(GTK_BOX(group), button);

    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkPopover*, gpointer d) {
                         auto* s = static_cast<Slider*>(d);
                         if (!s->bar->destroying) {
                             s->pressed = false;
                             s->flush();
                         }
                     }),
                     slider);

    syncers.emplace_back([label, slider](const State& st) {
        if (slider->pressed || slider->pending) {
            return;
        }
        if (!st.summary.opacity) {
            gtk_label_set_text(GTK_LABEL(label), MIXED);
            return;
        }
        const int pct = percent(*st.summary.opacity);
        gtk_label_set_text(GTK_LABEL(label), percentLabel(pct).c_str());
        slider->show(pct);
    });
    return group;
}

GtkWidget* ShapeStyleBar::buildOrder() {
    GtkWidget* group = hbox(0);
    auto button = [group](const char* icon, const char* tooltip, guint64 target) {
        GtkWidget* b = gtk_button_new_from_icon_name(icon);
        gtk_widget_set_tooltip_text(b, tooltip);
        xoj::util::gtk::setAccessibleLabel(b, tooltip);
        gtk_widget_set_focus_on_click(b, false);
        gtk_actionable_set_action_name(GTK_ACTIONABLE(b), "win.arrange-selection-order");
        gtk_actionable_set_action_target_value(GTK_ACTIONABLE(b), g_variant_new_uint64(target));
        gtk_box_append(GTK_BOX(group), b);
    };
    // Targets: EditSelection::OrderChange::BringToFront and SendToBack
    button("go-top-symbolic", _("Bring to Front (Ctrl+})"), 0);
    button("go-bottom-symbolic", _("Send to Back (Ctrl+{)"), 3);
    return group;
}

// ---------------------------------------------------------------------------------------------------------------------
// Custom colour
// ---------------------------------------------------------------------------------------------------------------------

void ShapeStyleBar::chooseCustomColor(GtkWidget* parent, std::optional<Color> initialColor,
                                      std::function<ShapeStyleEdit(Color)> edit) {
    // The same dialog as the palette's custom colour button
    xoj::util::GObjectSPtr<GtkColorDialog> dlg(gtk_color_dialog_new(), xoj::util::adopt);
    gtk_color_dialog_set_title(dlg.get(), _("Select color"));
    gtk_color_dialog_set_modal(dlg.get(), true);
    gtk_color_dialog_set_with_alpha(dlg.get(), false);

    struct DialogState {
        xoj::util::AliveToken alive;
        ShapeStyleBar* self;
        RowMode mode;
        size_t targetKey;
        std::function<ShapeStyleEdit(Color)> edit;
    };

    g_cancellable_cancel(colorDialogCancellable.get());
    colorDialogCancellable.reset(g_cancellable_new(), xoj::util::adopt);

    GdkRGBA initial = Util::rgb_to_GdkRGBA(initialColor.value_or(Colors::black));
    GtkRoot* root = gtk_widget_get_root(parent);
    gtk_color_dialog_choose_rgba(
            dlg.get(), GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : nullptr, &initial, colorDialogCancellable.get(),
            +[](GObject* src, GAsyncResult* res, gpointer data) {
                std::unique_ptr<DialogState> st(static_cast<DialogState*>(data));
                xoj::util::GErrorGuard err{};
                GdkRGBA* chosen =
                        gtk_color_dialog_choose_rgba_finish(GTK_COLOR_DIALOG(src), res, xoj::util::out_ptr(err));
                if (!chosen) {
                    return;
                }
                const Color c = Util::GdkRGBA_to_rgb(*chosen);
                gdk_rgba_free(chosen);
                if (!st->alive) {
                    return;
                }
                // The colour was picked for the shapes selected when the dialog opened
                ShapeStyleBar* self = st->self;
                const State now = self->source->state();
                if (now.mode == st->mode && now.targetKey == st->targetKey) {
                    self->apply(st->edit(c));
                }
            },
            new DialogState{alive.token(), this, last.mode, last.targetKey, std::move(edit)});
}

}  // namespace xoj::shapestyle
