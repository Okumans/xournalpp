#include "StyleBar.h"

#include <algorithm>  // for equal, find, max, clamp, mismatch
#include <cmath>      // for abs, lround, round
#include <cstdint>    // for uint8_t, uint32_t
#include <iterator>   // for size
#include <memory>     // for make_shared, make_unique
#include <string>     // for string, to_string
#include <utility>    // for move, pair
#include <vector>     // for vector

#include <gio/gio.h>  // for GCancellable
#include <pango/pango.h>

#include "control/ToolEnums.h"             // for ToolSize, EraserType
#include "control/stylebar/StyleOption.h"  // for StyleOption
#include "control/tools/TextEditor.h"
#include "gui/FontWindows.h"
#include "gui/form/BarControl.h"                    // for BarControl, BarHost
#include "gui/form/Field.h"                         // for Field
#include "gui/stylebar/PopoverOverCanvas.h"         // for keepOpenOverCanvas
#include "gui/stylebar/PopoverShortcuts.h"          // for passUndoAndRedo
#include "gui/stylebar/StylePreview.h"              // for newCorners, newPathMode, newHead, newNoFill, newHollowDot
#include "gui/stylebar/StyleRowBox.h"               // for XojStyleRowBox
#include "gui/toolbarMenubar/SizeDot.h"             // for newSizeDot, toolSizeName
#include "gui/toolbarMenubar/SizeOrFontItem.h"      // for FONT_SIZE_STEPS
#include "gui/toolbarMenubar/icon/ColorIcon.h"      // for newGtkImage
#include "gui/toolbarMenubar/model/ColorPalette.h"  // for Palette
#include "model/HighlightPresets.h"                 // for presets, TEXT_ALPHA
#include "model/LineStyle.h"                        // for LineStyle
#include "model/StrokeStyle.h"                      // for parseStyle
#include "util/Color.h"                             // for Color, Colors, Util::rgb_to_GdkRGBA, Util::GdkRGBA_to_rgb
#include "util/GtkUtil.h"                           // for setAccessibleLabel
#include "util/ShippedFonts.h"                      // for fontMap
#include "util/i18n.h"                              // for _, C_
#include "util/raii/GLibGuards.h"                   // for GErrorGuard
#include "util/raii/GObjectSPtr.h"                  // for GObjectSPtr

namespace xoj::stylebar {

namespace {

constexpr int SWATCH_SIZE = 20;
constexpr int SWATCH_COLUMNS = 5;
constexpr const char* MIXED = "—";
constexpr int FONT_FAMILY_MAX_CHARS = 14;
constexpr int OPTION_TITLE_CHARS = 20;

/// In StyleGroup order (the display order). The size is deduced: a group added to the enum fails the assertion.
constexpr const char* GROUP_NAMES[] = {"stroke",    "fill",    "eraserMode", "width", "lineStyle", "drawingMode",
                                       "corners",   "path",    "heads",      "font",  "textStyle", "textColor",
                                       "textAlign", "opacity", "link",       "align", "order"};
static_assert(std::size(GROUP_NAMES) == STYLE_GROUP_COUNT, "GROUP_NAMES must name every StyleGroup, in order");

size_t index(StyleGroup g) { return static_cast<size_t>(g); }

/// The group's title in the "⋯" menu
const char* groupTitle(StyleGroup g) {
    switch (g) {
        case StyleGroup::Stroke:
            return _("Stroke");
        case StyleGroup::Fill:
            return _("Fill");
        case StyleGroup::EraserMode:
            return _("Eraser");
        case StyleGroup::Width:
            return _("Width");
        case StyleGroup::LineStyle:
            return _("Line style");
        case StyleGroup::DrawingMode:
            return _("Draw");
        case StyleGroup::Corners:
            return _("Corners");
        case StyleGroup::Path:
            return _("Path");
        case StyleGroup::Heads:
            return _("Heads");
        case StyleGroup::Font:
            return _("Font");
        case StyleGroup::TextStyle:
            return _("Style");
        case StyleGroup::TextColor:
            return _("Text color");
        case StyleGroup::TextAlign:
            return _("Align text");
        case StyleGroup::Opacity:
            return _("Opacity");
        case StyleGroup::Link:
            return _("Link");
        case StyleGroup::Align:
            return _("Align");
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
    return l;
}

/// The size of the stroke width circles of the Width group
constexpr int SIZE_DOT_PIXELS = 18;

GtkWidget* hbox(int spacing) { return gtk_box_new(GTK_ORIENTATION_HORIZONTAL, spacing); }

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

void setSelectedClass(GtkWidget* w, bool selected) {
    if (selected) {
        gtk_widget_add_css_class(w, "selected");
    } else {
        gtk_widget_remove_css_class(w, "selected");
    }
}

/// While a text is edited or something is selected, the keys go on with it when a popover has closed
bool keyboardBelongsToCanvas(ContextKind kind) {
    return kind == ContextKind::TextEditor || kind == ContextKind::Selection;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Helpers owned by the bar
// ---------------------------------------------------------------------------------------------------------------------

/**
 * One instance of the controls of a group. The handlers live as long as their widgets, also while they run, but do
 * nothing once the instance is gone: a widget may be used a little longer than that.
 */
struct StyleBar::Controls: public std::enable_shared_from_this<StyleBar::Controls> {
    Controls(StyleBar* bar, Placement placement): bar(bar), placement(placement) {}

    StyleBar* bar;
    Placement placement;
    GtkWidget* widget = nullptr;
    /// Of an option, for the menu. Empty if its control has the name
    std::string title;
    /// Update the controls to a state
    std::vector<std::function<void(const StyleBarState&)>> syncers;
    std::vector<GtkPopover*> popovers;
    std::vector<std::shared_ptr<Slider>> sliders;
    /// The window which was opened last for a color or a font
    xoj::util::GObjectSPtr<GCancellable> dialog;

    ~Controls() { closeDialog(); }
    void closeDialog() {
        if (dialog) {
            g_cancellable_cancel(dialog.get());
        }
    }
    GCancellable* newDialog() {
        closeDialog();
        dialog.reset(g_cancellable_new(), xoj::util::adopt);
        return dialog.get();
    }

    /// Runs `fn` at the signal, which must return nothing, unless the bar is just showing a state
    void on(gpointer object, const char* signal, std::function<void()> fn) {
        onAlways(object, signal, [bar = bar, fn = std::move(fn)]() {
            if (!bar->syncing) {
                fn();
            }
        });
    }
    /// The same, also while the bar is showing a state
    void onAlways(gpointer object, const char* signal, std::function<void()> fn) {
        struct Handler {
            Handler(std::weak_ptr<Controls> owner, std::function<void()> fn, std::shared_ptr<size_t> count):
                    owner(std::move(owner)), fn(std::move(fn)), count(std::move(count)) {
                ++*this->count;
            }
            ~Handler() { --*count; }
            std::weak_ptr<Controls> owner;
            std::function<void()> fn;
            std::shared_ptr<size_t> count;
        };
        // Swapped: whatever else the signal has comes after the first argument, and is left alone
        g_signal_connect_data(
                object, signal, G_CALLBACK(+[](gpointer d) {
                    auto* h = static_cast<Handler*>(d);
                    // Held: the function may end the group it belongs to
                    if (const auto owner = h->owner.lock()) {
                        h->fn();
                    }
                }),
                new Handler(weak_from_this(), std::move(fn), bar->handlers),
                +[](gpointer d, GClosure*) { delete static_cast<Handler*>(d); }, G_CONNECT_SWAPPED);
    }
};

/**
 * One undo step per slider gesture: while the pointer is down only `live` runs (the label follows); the value is
 * committed on release. A value change without a pointer (keyboard step, scroll) commits at once. An uncommitted value
 * is committed when the popover closes (see newMenuButton), and dropped when the target changes.
 */
struct StyleBar::Slider {
    std::weak_ptr<Controls> owner;
    GtkRange* range = nullptr;
    double min = 0;
    double step = 1;
    bool pressed = false;
    std::optional<double> pending;
    std::function<void(double)> live;
    std::function<void(double)> commit;

    void flush() {
        if (auto v = pending) {
            pending.reset();
            if (const auto held = owner.lock()) {
                commit(*v);
            }
        }
    }
    void press() { pressed = true; }
    /// The pointer cannot be down any more, as when the popover closes
    void finish() {
        const bool held = std::exchange(pressed, false);
        if (pending) {
            flush();
        } else if (const auto controls = owner.lock(); held && controls) {
            controls->bar->refresh();  // What came meanwhile was not shown
        }
    }
    /// The value was meant for something else
    void drop() {
        pressed = false;
        pending.reset();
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

struct StyleBar::SwatchGrid: public std::enable_shared_from_this<StyleBar::SwatchGrid> {
    struct Entry: Swatch {
        GtkWidget* button;
    };

    std::weak_ptr<Controls> owner;
    GtkGrid* grid = nullptr;
    std::function<std::optional<Color>(const StyleBarState&)> current;
    std::function<void(Color)> picked;
    std::function<std::vector<Swatch>()> colors;
    int columns = SWATCH_COLUMNS;
    std::vector<Entry> swatches;

    void mark(const StyleBarState& st) {
        const std::optional<Color> c = current(st);
        for (auto& sw: swatches) {
            setSelectedClass(sw.button, c && opaque(*c) == sw.color);
        }
    }

    /// The swatch buttons carry their colour
    void rebuild() {
        const auto controls = owner.lock();
        if (!controls) {
            return;
        }
        const std::vector<Swatch> wanted = colors();
        const bool unchanged =
                std::equal(swatches.begin(), swatches.end(), wanted.begin(), wanted.end(),
                           [](const Swatch& a, const Swatch& b) { return a.color == b.color && a.name == b.name; });
        if (unchanged) {
            mark(controls->bar->last);
            return;
        }
        for (auto& sw: swatches) {
            gtk_grid_remove(grid, sw.button);
        }
        swatches.clear();
        int position = 0;
        for (const auto& [color, name]: wanted) {
            GtkWidget* b = gtk_button_new();
            gtk_widget_add_css_class(b, "flat");
            gtk_widget_add_css_class(b, "style-bar-swatch");
            gtk_widget_set_focus_on_click(b, false);
            gtk_button_set_child(GTK_BUTTON(b), ColorIcon::newGtkImage(color, SWATCH_SIZE));
            gtk_widget_set_tooltip_text(b, name.c_str());
            xoj::util::gtk::setAccessibleLabel(b, name.c_str());
            gtk_grid_attach(grid, b, position % columns, position / columns, 1, 1);
            ++position;
            g_object_set_data(G_OBJECT(b), "xoj-swatch-color", GUINT_TO_POINTER(static_cast<uint32_t>(color)));
            controls->on(b, "clicked", [self = shared_from_this(), b]() {
                self->picked(Color(
                        static_cast<uint32_t>(GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(b), "xoj-swatch-color")))));
            });
            swatches.push_back({{color, name}, b});
        }
        mark(controls->bar->last);
    }
};

void StyleBar::onClicked(GtkWidget* button, std::function<void()> fn) {
    building->on(button, "clicked", std::move(fn));
}

void StyleBar::onToggled(GtkWidget* toggle, std::function<void(bool)> fn) {
    building->on(toggle, "toggled",
                 [toggle, fn = std::move(fn)]() { fn(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(toggle))); });
}

void StyleBar::scheduleFocusCanvas() {
    if (!keyboardBelongsToCanvas(last.kind) || !focusCanvas) {
        return;
    }
    GtkRoot* root = gtk_widget_get_root(GTK_WIDGET(revealer));
    if (root && gtk_root_get_focus(root) && !focusIsInRow()) {
        return;  // it has gone elsewhere already: that is why the popover has closed
    }
    struct PendingFocus {
        xoj::util::AliveToken token;
        StyleBar* bar;
    };
    g_idle_add_full(
            G_PRIORITY_DEFAULT_IDLE,
            +[](gpointer data) -> gboolean {
                auto* pf = static_cast<PendingFocus*>(data);
                if (pf->token && keyboardBelongsToCanvas(pf->bar->last.kind) && pf->bar->focusCanvas) {
                    for (const auto& controls: pf->bar->allControls()) {
                        for (GtkPopover* p: controls->popovers) {
                            if (gtk_widget_get_visible(GTK_WIDGET(p))) {
                                return G_SOURCE_REMOVE;
                            }
                        }
                    }
                    pf->bar->focusCanvas();
                }
                return G_SOURCE_REMOVE;
            },
            new PendingFocus{alive.token(), this}, +[](gpointer data) { delete static_cast<PendingFocus*>(data); });
}

void StyleBar::apply(const StyleEdit& edit) {
    if (last.kind != ContextKind::Hidden) {
        source->apply(edit);
    }
}

GtkWidget* StyleBar::newMenuButton(GtkWidget* content, const char* tooltip, GtkWidget** popoverOut) {
    GtkWidget* button = gtk_menu_button_new();
    gtk_widget_set_tooltip_text(button, tooltip);
    xoj::util::gtk::setAccessibleLabel(button, tooltip);
    gtk_widget_set_focus_on_click(button, false);
    gtk_menu_button_set_always_show_arrow(GTK_MENU_BUTTON(button), true);
    GtkWidget* popover = gtk_popover_new();
    gtk_widget_add_css_class(popover, "style-bar-popover");
    gtk_popover_set_child(GTK_POPOVER(popover), content);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), popover);
    building->popovers.push_back(GTK_POPOVER(popover));
    xoj::stylebar::passUndoAndRedo(GTK_POPOVER(popover));

    // When a popover closes while editing text or with a selection, restore canvas focus after GTK finishes popover
    // teardown (GTK4 returns focus to the parent GtkMenuButton after emitting "closed").
    building->on(popover, "closed", [this]() {
        if (!morePopover || !gtk_widget_get_visible(GTK_WIDGET(morePopover))) {
            scheduleFocusCanvas();
        }
    });
    // Also while the bar shows values: a slider which stays held would show no other value ever again
    building->onAlways(popover, "closed", [popover, controls = building.get()]() {
        for (const auto& s: std::vector(controls->sliders)) {
            if (gtk_widget_is_ancestor(GTK_WIDGET(s->range), popover)) {
                s->finish();
            }
        }
    });

    if (popoverOut) {
        *popoverOut = popover;
    }
    return button;
}

auto StyleBar::newSlider(double min, double max, double step, std::function<void(double)> live,
                         std::function<void(double)> commit) -> std::shared_ptr<Slider> {
    const auto s = building->sliders.emplace_back(std::make_shared<Slider>());
    s->owner = building;
    s->min = min;
    s->step = step;
    s->live = std::move(live);
    s->commit = std::move(commit);
    GtkWidget* scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, min, max, step);
    s->range = GTK_RANGE(scale);
    gtk_widget_add_css_class(scale, "style-bar-scale");
    gtk_scale_set_draw_value(GTK_SCALE(scale), false);
    gtk_range_set_round_digits(s->range, -1);  // It snaps below
    gtk_range_set_increments(s->range, step, step);
    gtk_widget_set_size_request(scale, 196, -1);
    gtk_widget_set_hexpand(scale, true);

    building->on(scale, "value-changed", [s]() {
        const double v = gtk_range_get_value(s->range);
        // A value shown from the state is exact (e.g. 37 %): only the user's values snap. Pointer positions fall
        // between the steps: snap (this signal is emitted again)
        const double snapped = std::min(s->min + std::round((v - s->min) / s->step) * s->step,
                                        gtk_adjustment_get_upper(gtk_range_get_adjustment(s->range)));
        if (std::abs(snapped - v) > 1e-9 * std::max(1.0, std::abs(v))) {
            gtk_range_set_value(s->range, snapped);
            return;
        }
        s->pending = v;
        s->live(v);
        if (!s->pressed) {
            s->flush();
        }
    });

    // The press must be seen before the range moves its value: capture phase, and never claim the event
    GtkEventController* legacy = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(legacy, GTK_PHASE_CAPTURE);
    g_signal_connect_data(
            legacy, "event", G_CALLBACK(+[](GtkEventControllerLegacy*, GdkEvent* e, gpointer d) -> gboolean {
                const auto& s = *static_cast<std::shared_ptr<Slider>*>(d);
                switch (gdk_event_get_event_type(e)) {
                    case GDK_BUTTON_PRESS:
                    case GDK_TOUCH_BEGIN:
                        s->press();
                        break;
                    case GDK_BUTTON_RELEASE:
                    case GDK_TOUCH_END:
                    case GDK_TOUCH_CANCEL:
                        s->finish();
                        break;
                    default:
                        break;
                }
                return false;
            }),
            new std::shared_ptr<Slider>(s),
            +[](gpointer d, GClosure*) { delete static_cast<std::shared_ptr<Slider>*>(d); }, G_CONNECT_DEFAULT);
    gtk_widget_add_controller(scale, legacy);
    return s;
}

void StyleBar::holdSlider(GtkRange* range, bool down) {
    for (const auto& controls: allControls()) {
        for (const auto& s: std::vector(controls->sliders)) {
            if (s->range == range) {
                down ? s->press() : s->finish();
            }
        }
    }
}

auto StyleBar::buildOpacitySection(const char* tooltip, std::function<void(double)> live,
                                   std::function<void(double)> commit) -> OpacitySection {
    GtkWidget* root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_add_css_class(root, "style-bar-opacity-section");

    GtkWidget* header = hbox(8);
    GtkWidget* title = caption(_("Opacity"));
    gtk_widget_set_halign(title, GTK_ALIGN_START);
    gtk_widget_set_hexpand(title, true);
    gtk_box_append(GTK_BOX(header), title);

    GtkWidget* valueLabel = gtk_label_new("");
    gtk_widget_add_css_class(valueLabel, "numeric");
    gtk_widget_add_css_class(valueLabel, "style-bar-opacity-value");
    gtk_widget_set_halign(valueLabel, GTK_ALIGN_END);
    gtk_label_set_width_chars(GTK_LABEL(valueLabel), 5);
    gtk_label_set_xalign(GTK_LABEL(valueLabel), 1);
    gtk_box_append(GTK_BOX(header), valueLabel);
    gtk_box_append(GTK_BOX(root), header);

    const auto slider = newSlider(
            0, 100, 10,
            [valueLabel, live = std::move(live)](double v) {
                const std::string text = percentLabel(static_cast<int>(std::lround(v)));
                gtk_label_set_text(GTK_LABEL(valueLabel), text.c_str());
                if (live) {
                    live(v);
                }
            },
            std::move(commit));
    GtkWidget* scale = GTK_WIDGET(slider->range);
    gtk_widget_set_tooltip_text(scale, tooltip);
    xoj::util::gtk::setAccessibleLabel(scale, tooltip);
    gtk_box_append(GTK_BOX(root), scale);

    return OpacitySection{root, valueLabel, slider};
}

auto StyleBar::newSwatchGrid(std::function<std::optional<Color>(const StyleBarState&)> current,
                             std::function<void(Color)> picked, std::function<std::vector<Swatch>()> colors,
                             int columns) -> std::shared_ptr<SwatchGrid> {
    const auto g = std::make_shared<SwatchGrid>();
    g->owner = building;
    g->grid = GTK_GRID(gtk_grid_new());
    gtk_grid_set_row_spacing(g->grid, 6);
    gtk_grid_set_column_spacing(g->grid, 6);
    // Keep the symmetrical grid centred inside the popover
    gtk_widget_set_halign(GTK_WIDGET(g->grid), GTK_ALIGN_CENTER);
    g->current = std::move(current);
    g->picked = std::move(picked);
    g->colors = std::move(colors);
    g->columns = columns;
    building->syncers.emplace_back([g](const StyleBarState& st) { g->mark(st); });
    return g;
}

auto StyleBar::newPaletteGrid(std::function<std::optional<Color>(const StyleBarState&)> current,
                              std::function<void(Color)> picked) -> std::shared_ptr<SwatchGrid> {
    return newSwatchGrid(
            std::move(current), std::move(picked),
            [this]() {
                const Palette& p = palette();
                std::vector<Swatch> colors;
                for (size_t i = 0; i < p.size(); ++i) {
                    colors.push_back({opaque(p.getColorAt(i).getColor()), p.getColorAt(i).getName()});
                }
                return colors;
            },
            SWATCH_COLUMNS);
}

GtkWidget* StyleBar::newActionButton(const char* name, GtkWidget* icon, const char* text, const char* tooltip) {
    GtkWidget* button = gtk_button_new();
    gtk_widget_set_name(button, name);
    gtk_widget_add_css_class(button, "style-bar-action-btn");
    gtk_widget_set_focus_on_click(button, false);
    GtkWidget* content = hbox(6);
    gtk_widget_set_halign(content, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(content), icon);
    gtk_box_append(GTK_BOX(content), gtk_label_new(text));
    gtk_button_set_child(GTK_BUTTON(button), content);
    gtk_widget_set_tooltip_text(button, tooltip);
    xoj::util::gtk::setAccessibleLabel(button, tooltip);
    return button;
}

// ---------------------------------------------------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------------------------------------------------

StyleBar::StyleBar(GtkRevealer* revealer, GtkBox* slot, StyleBarSource* source, PaletteGetter palette):
        revealer(revealer), slot(slot), source(source), palette(std::move(palette)) {
    GtkWidget* r = xoj_style_row_box_new();
    row.reset(r, xoj::util::ref);
    gtk_widget_set_name(r, "styleBarRow");
    gtk_widget_add_css_class(r, "style-bar-row");
    gtk_widget_add_css_class(r, "toolbar");
    gtk_widget_set_hexpand(r, false);
    gtk_widget_set_halign(r, GTK_ALIGN_FILL);

    // What does not fit goes into "⋯": the same groups again, one entry each
    more = gtk_menu_button_new();
    gtk_widget_set_name(more, "styleBarMore");
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(more), "view-more-horizontal-symbolic");
    gtk_widget_set_tooltip_text(more, _("More style options"));
    xoj::util::gtk::setAccessibleLabel(more, _("More style options"));
    gtk_widget_set_focus_on_click(more, false);
    gtk_widget_set_valign(more, GTK_ALIGN_CENTER);
    GtkWidget* menu = gtk_popover_new();
    morePopover = GTK_POPOVER(menu);
    gtk_widget_add_css_class(menu, "style-bar-popover");
    gtk_widget_add_css_class(menu, "style-bar-menu");
    menuList = GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL, 4));
    gtk_popover_set_child(morePopover, GTK_WIDGET(menuList));
    menuTitles.reset(gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL), xoj::util::adopt);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(more), menu);
    own = std::make_shared<Controls>(this, Placement::Row);
    own->popovers.push_back(morePopover);
    own->on(menu, "closed", [this]() { scheduleFocusCanvas(); });
    xoj::stylebar::passUndoAndRedo(morePopover);
    xoj_style_row_box_set_more(XOJ_STYLE_ROW_BOX(r), more);
    xoj_style_row_box_set_overflow_callback(XOJ_STYLE_ROW_BOX(r), [this]() { updateMenuRows(); });
    for (size_t i = 0; i < STYLE_GROUP_COUNT; ++i) {
        addGroup(static_cast<StyleGroup>(i));
    }
    gtk_box_append(slot, r);

    childRevealedHandlerId =
            g_signal_connect(revealer, "notify::child-revealed", G_CALLBACK(+[](GObject* obj, GParamSpec*, gpointer d) {
                                 auto* bar = static_cast<StyleBar*>(d);
                                 if (bar->destroying) {
                                     return;
                                 }
                                 auto* rev = GTK_REVEALER(obj);
                                 if (!gtk_revealer_get_reveal_child(rev) && !gtk_revealer_get_child_revealed(rev)) {
                                     gtk_widget_set_visible(GTK_WIDGET(rev), false);
                                     bar->removeEnded();
                                 }
                             }),
                             this);
    source->setStateListener([this]() { refresh(); });
    refresh();
}

StyleBar::~StyleBar() {
    source->setStateListener({});
    destroying = true;
    alive.invalidate();
    if (childRevealedHandlerId != 0 && revealer) {
        g_signal_handler_disconnect(revealer, childRevealedHandlerId);
        childRevealedHandlerId = 0;
    }
    std::vector<GtkPopover*> popovers;
    for (const auto& controls: allControls()) {
        popovers.insert(popovers.end(), controls->popovers.begin(), controls->popovers.end());
    }
    // The widgets may outlive the bar (the window is destroyed later): without the instances their handlers do nothing
    groups.clear();
    own.reset();
    for (GtkPopover* p: popovers) {
        gtk_popover_popdown(p);
    }
    xoj_style_row_box_set_overflow_callback(XOJ_STYLE_ROW_BOX(row.get()), {});
    xoj_style_row_box_stop_width_animation(XOJ_STYLE_ROW_BOX(row.get()));
    if (gtk_widget_get_parent(row.get()) == GTK_WIDGET(slot)) {
        gtk_box_remove(slot, row.get());
    }
    row.reset();
    more = nullptr;
    morePopover = nullptr;
    menuList = nullptr;
    gtk_revealer_set_reveal_child(revealer, false);
    gtk_widget_set_can_target(GTK_WIDGET(revealer), false);
    gtk_widget_set_visible(GTK_WIDGET(revealer), false);
}

void StyleBar::setAllowed(bool allowed) {
    if (this->allowed != allowed) {
        this->allowed = allowed;
        refresh();
    }
}

void StyleBar::setFocusCanvasCallback(std::function<void()> callback) { focusCanvas = std::move(callback); }

bool StyleBar::focusIsInRow() const {
    GtkRoot* root = gtk_widget_get_root(GTK_WIDGET(revealer));
    GtkWidget* focus = root ? gtk_root_get_focus(root) : nullptr;
    // The popovers are children of their buttons, so they count as well
    return focus && (focus == GTK_WIDGET(revealer) || gtk_widget_is_ancestor(focus, GTK_WIDGET(revealer)));
}

auto StyleBar::findGroup(const Subject& subject) const -> const Group* {
    const auto it = std::find_if(groups.begin(), groups.end(), [&](const Group& g) { return g.subject == subject; });
    return it == groups.end() ? nullptr : &*it;
}

GtkWidget* StyleBar::groupWidget(StyleGroup group) const {
    const Group* g = findGroup(group);
    return g ? g->row->widget : nullptr;
}

GtkWidget* StyleBar::menuGroupWidget(StyleGroup group) const {
    const Group* g = findGroup(group);
    return g ? g->menuEntry : nullptr;
}

auto StyleBar::allControls() const -> std::vector<std::shared_ptr<Controls>> {
    std::vector<std::shared_ptr<Controls>> all;
    for (const Group& g: groups) {
        all.push_back(g.row);
        all.push_back(g.menu);
    }
    if (own) {
        all.push_back(own);
    }
    return all;
}

GtkWidget* StyleBar::moreButton() const { return more; }

void StyleBar::addCaption(GtkWidget* box, const char* text) {
    if (building->placement == Placement::Row) {
        gtk_box_append(GTK_BOX(box), caption(text));
    }
}

void StyleBar::addGroup(Subject subject) {
    Group group{subject, buildGroup(subject, Placement::Row), buildGroup(subject, Placement::Menu)};
    building = group.menu;
    group.menuEntry = buildMenuEntry(subject, group.menu->widget);
    building.reset();
    xoj_style_row_box_append_group(XOJ_STYLE_ROW_BOX(row.get()), group.row->widget);
    gtk_box_append(menuList, group.menuEntry);
    groups.push_back(std::move(group));
}

void StyleBar::removeGroup(const Subject& subject) {
    const auto it = std::find_if(groups.begin(), groups.end(), [&](const Group& g) { return g.subject == subject; });
    if (it == groups.end()) {
        return;
    }
    GtkRoot* root = gtk_widget_get_root(GTK_WIDGET(revealer));
    GtkWidget* focus = root ? gtk_root_get_focus(root) : nullptr;
    const bool hadFocus =
            focus && (gtk_widget_is_ancestor(focus, it->row->widget) || gtk_widget_is_ancestor(focus, it->menuEntry));
    ended.emplace_back(it->row->widget, it->menuEntry);
    std::vector<GtkPopover*> popovers = it->row->popovers;
    popovers.insert(popovers.end(), it->menu->popovers.begin(), it->menu->popovers.end());
    // From here on its handlers do nothing: a popover which closes now stores nothing
    groups.erase(it);
    if (hadFocus && focusCanvas) {
        focusCanvas();  // A window without a focus has no tool keys
    }
    for (GtkPopover* p: popovers) {
        gtk_popover_popdown(p);
    }
}

void StyleBar::removeEnded() {
    if (ended.empty()) {
        return;
    }
    for (const auto& [inRow, inMenu]: ended) {
        gtk_widget_set_visible(inRow, false);
        gtk_widget_set_visible(inMenu, false);
    }
    struct Removal {
        xoj::util::AliveToken token;
        StyleBar* bar;
        std::vector<std::pair<GtkWidget*, GtkWidget*>> widgets;
    };
    g_idle_add_full(
            G_PRIORITY_HIGH,
            +[](gpointer data) -> gboolean {
                const auto* removal = static_cast<Removal*>(data);
                if (removal->token) {
                    for (const auto& [inRow, inMenu]: removal->widgets) {
                        xoj_style_row_box_remove_group(XOJ_STYLE_ROW_BOX(removal->bar->row.get()), inRow);
                        gtk_box_remove(removal->bar->menuList, inMenu);
                    }
                }
                return G_SOURCE_REMOVE;
            },
            new Removal{alive.token(), this, std::exchange(ended, {})},
            +[](gpointer data) { delete static_cast<Removal*>(data); });
}

void StyleBar::updateOptions(const std::vector<std::shared_ptr<StyleOption>>& wanted) {
    const auto current = [this]() {
        std::vector<std::shared_ptr<StyleOption>> options;
        for (const Group& g: groups) {
            if (const auto* option = std::get_if<std::shared_ptr<StyleOption>>(&g.subject)) {
                options.push_back(*option);
            }
        }
        return options;
    };
    for (const auto& option: current()) {
        if (std::find(wanted.begin(), wanted.end(), option) == wanted.end()) {
            removeGroup(option);
        }
    }
    // Groups are only added at the end: what comes after a new one is made again
    const auto kept = current();
    const auto same = static_cast<size_t>(std::mismatch(kept.begin(), kept.end(), wanted.begin(), wanted.end()).first -
                                          kept.begin());
    for (size_t n = same; n < kept.size(); ++n) {
        removeGroup(kept[n]);
    }
    for (size_t n = same; n < wanted.size(); ++n) {
        addGroup(wanted[n]);
    }
}

GtkWidget* StyleBar::buildMenuEntry(const Subject& subject, GtkWidget* controls) {
    GtkWidget* entry = hbox(12);
    gtk_widget_add_css_class(entry, "style-bar-menu-entry");
    const auto* group = std::get_if<StyleGroup>(&subject);
    GtkWidget* title = gtk_label_new(group ? groupTitle(*group) : building->title.c_str());
    gtk_widget_add_css_class(title, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_size_group_add_widget(menuTitles.get(), title);
    gtk_box_append(GTK_BOX(entry), title);
    gtk_widget_set_halign(controls, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(entry), controls);
    if (!group) {
        gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(title), OPTION_TITLE_CHARS);
    } else if (*group == StyleGroup::Heads) {
        // The Shape tool has one head style
        building->syncers.emplace_back([title](const StyleBarState& st) {
            gtk_label_set_text(GTK_LABEL(title), st.kind == ContextKind::Tool ? _("Head") : _("Heads"));
        });
    } else if (*group == StyleGroup::Stroke) {
        building->syncers.emplace_back([title](const StyleBarState& st) {
            gtk_label_set_text(GTK_LABEL(title), st.colorOnlyLabel ? _("Color") : _("Stroke"));
        });
    } else if (*group == StyleGroup::TextColor) {
        // With the highlight next to it, it is not the text color alone
        building->syncers.emplace_back([title](const StyleBarState& st) {
            gtk_label_set_text(GTK_LABEL(title), st.showTextHighlight ? _("Color") : _("Text color"));
        });
    }
    // Shown by updateMenuRows() while the group applies but does not fit in the row
    gtk_widget_set_visible(entry, false);
    return entry;
}

void StyleBar::updateMenuRows() {
    const auto& overflow = xoj_style_row_box_get_overflow(XOJ_STYLE_ROW_BOX(row.get()));
    for (const Group& g: groups) {
        // Until the next allocation, the menu keeps the groups that did not fit last time, if they still apply
        const bool on = gtk_widget_get_visible(g.row->widget) &&
                        std::find(overflow.begin(), overflow.end(), g.row->widget) != overflow.end();
        if (gtk_widget_get_visible(g.menuEntry) != on) {
            gtk_widget_set_visible(g.menuEntry, on);
        }
    }
}

auto StyleBar::buildGroup(const Subject& subject, Placement placement) -> std::shared_ptr<Controls> {
    building = std::make_shared<Controls>(this, placement);
    std::string name = placement == Placement::Row ? "styleBarGroup-" : "styleBarMenuGroup-";
    if (const auto* group = std::get_if<StyleGroup>(&subject)) {
        building->widget = buildContent(*group);
        name += GROUP_NAMES[index(*group)];
    } else {
        const auto& option = std::get<std::shared_ptr<StyleOption>>(subject);
        building->widget = buildOption(option);
        name += "option-" + option->getField().getId();
    }
    GtkWidget* w = building->widget;
    gtk_widget_set_name(w, name.c_str());
    gtk_widget_add_css_class(w, "style-bar-group");
    gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
    return std::exchange(building, nullptr);
}

GtkWidget* StyleBar::buildContent(StyleGroup group) {
    switch (group) {
        case StyleGroup::Stroke:
            return buildStroke();
        case StyleGroup::Fill:
            return buildFill();
        case StyleGroup::EraserMode:
            return buildEraserMode();
        case StyleGroup::Width:
            return buildWidth();
        case StyleGroup::LineStyle:
            return buildLineStyle();
        case StyleGroup::DrawingMode:
            return buildDrawingMode();
        case StyleGroup::Corners:
            return buildCorners();
        case StyleGroup::Path:
            return buildPath();
        case StyleGroup::Heads:
            return buildHeads();
        case StyleGroup::Font:
            return buildFont();
        case StyleGroup::TextStyle:
            return buildTextStyle();
        case StyleGroup::TextColor:
            return buildTextColor();
        case StyleGroup::TextAlign:
            return buildTextAlign();
        case StyleGroup::Opacity:
            return buildOpacity();
        case StyleGroup::Link:
            return buildLink();
        case StyleGroup::Align:
            return buildAlign();
        case StyleGroup::Order:
            return buildOrder();
    }
    return nullptr;
}

class StyleBar::OptionHost final: public xoj::form::BarHost {
public:
    OptionHost(StyleBar& bar, std::shared_ptr<StyleOption> option):
            bar(bar), option(std::move(option)), owner(bar.building) {}

    std::string store(const xoj::json::Value& value, const xoj::form::PickedFile* picked) override {
        const auto held = owner.lock();
        if (!held) {
            return {};
        }
        std::string refusal = option->store(value, picked);
        if (refusal.empty()) {
            bar.refresh();
        }
        return refusal;
    }
    void tell(const std::string& refusal) override {
        const auto held = owner.lock();
        if (!held) {
            return;
        }
        bar.refresh();
        option->tell(refusal);
    }
    void choose(const xoj::json::Value& value, const xoj::form::PickedFile* picked) override {
        // The check may take the tool away, and with it this object
        const auto held = owner.lock();
        if (const std::string refusal = store(value, picked); !refusal.empty()) {
            tell(refusal);
        }
    }
    void on(gpointer object, const char* signal, std::function<void()> fn) override {
        if (const auto controls = owner.lock()) {
            controls->on(object, signal, std::move(fn));
        }
    }
    Menu newMenu(GtkWidget* content) override {
        GtkWidget* popover = nullptr;
        GtkWidget* button = bar.newMenuButton(content, option->getField().getLabel().c_str(), &popover);
        return {button, GTK_POPOVER(popover)};
    }
    GtkWidget* newColorButton(const char* name, const char* tooltip, std::function<Color()> current,
                              std::function<void(Color)> picked) override {
        return bar.newColorButton(
                name, tooltip,
                [current = std::move(current)](const StyleBarState&) { return std::optional(current()); },
                std::move(picked));
    }
    Slider newSlider(double min, double max, double step, std::function<void(double)> live,
                     std::function<void(double)> commit) override {
        const auto slider = bar.newSlider(min, max, step, std::move(live), std::move(commit));
        return {GTK_WIDGET(slider->range), [slider](double v) { slider->show(v); }};
    }

private:
    StyleBar& bar;
    std::shared_ptr<StyleOption> option;
    std::weak_ptr<Controls> owner;
};

GtkWidget* StyleBar::buildOption(const std::shared_ptr<StyleOption>& option) {
    struct Parts {
        std::unique_ptr<xoj::form::BarHost> host;
        std::unique_ptr<xoj::form::BarControl> control;  ///< Ends before the host
    };
    const auto parts = std::make_shared<Parts>();
    // Before those which the control asks for: they show what it has
    building->syncers.emplace_back([parts, option](const StyleBarState&) { parts->control->show(option->getValue()); });
    const xoj::form::Field& field = option->getField();
    parts->host = std::make_unique<OptionHost>(*this, option);
    parts->control = field.makeBarControl(*parts->host);
    GtkWidget* group = hbox(4);
    if (parts->control->needsName()) {
        building->title = field.getShortLabel();
        addCaption(group, field.getShortLabel().c_str());
        if (GtkWidget* name = gtk_widget_get_first_child(group)) {
            gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(name), OPTION_TITLE_CHARS);
        }
    }
    gtk_box_append(GTK_BOX(group), parts->control->getWidget());
    return group;
}

// ---------------------------------------------------------------------------------------------------------------------
// Refresh
// ---------------------------------------------------------------------------------------------------------------------

void StyleBar::refresh() {
    if (destroying) {
        return;
    }
    StyleBarState st = source->state();
    if (st.groups.empty() && st.kind != ContextKind::Hidden) {
        finalizeGroups(st);
    }
    const bool targetChanged = st.kind != last.kind || st.targetKey != last.targetKey;
    if (targetChanged) {
        // Never apply a value meant for the old target to the new one
        for (const auto& controls: allControls()) {
            for (const auto& s: controls->sliders) {
                s->drop();
            }
        }
    }
    last = st;
    if (st.kind == ContextKind::Tool && st.toolFillAlpha) {
        // A shape fill turned on from None takes the opacity the tool stores
        fillAlpha = *st.toolFillAlpha;
    }

    const bool shown = st.kind != ContextKind::Hidden && allowed;
    // Hiding the widget that holds the keyboard focus leaves the window without one, and the tool keys stop working
    // until a click on the canvas: hand the focus to the canvas first (and again once hidden, a closing popover may
    // give the focus back to its button meanwhile)
    const bool focusInRow = !shown && focusIsInRow();
    if (focusInRow && focusCanvas) {
        focusCanvas();
    }

    syncing = true;
    if (targetChanged) {
        for (const auto& controls: allControls()) {
            for (GtkPopover* p: controls->popovers) {
                if (gtk_widget_get_visible(GTK_WIDGET(p))) {
                    gtk_popover_popdown(p);
                }
            }
        }
    }

    const bool wasShown = gtk_revealer_get_reveal_child(revealer);
    const int prevWidth = wasShown ? gtk_widget_get_width(row.get()) : 0;

    updateOptions(st.options);
    if (shown) {
        removeEnded();
        gtk_widget_set_visible(GTK_WIDGET(revealer), true);
        gtk_widget_set_can_target(GTK_WIDGET(revealer), true);
        if (!gtk_revealer_get_reveal_child(revealer)) {
            gtk_revealer_set_reveal_child(revealer, true);
        }
    } else {
        // Stop accepting pointer events immediately so clicks pass straight through to the canvas during slide-out
        gtk_widget_set_can_target(GTK_WIDGET(revealer), false);
        if (gtk_revealer_get_reveal_child(revealer)) {
            gtk_revealer_set_reveal_child(revealer, false);
        }
        // Hide synchronously if there is no transition or if the revealer is not currently revealed; otherwise
        // notify::child-revealed hides it once the slide-up animation completes.
        const bool hasTransition = gtk_revealer_get_transition_type(revealer) != GTK_REVEALER_TRANSITION_TYPE_NONE &&
                                   gtk_revealer_get_transition_duration(revealer) > 0;
        if (!hasTransition || !gtk_revealer_get_child_revealed(revealer)) {
            gtk_widget_set_visible(GTK_WIDGET(revealer), false);
            removeEnded();
        }
    }
    if (!wasShown || !shown) {
        xoj_style_row_box_stop_width_animation(XOJ_STYLE_ROW_BOX(row.get()));
    }
    if (focusInRow && focusCanvas) {
        focusCanvas();
    }
    if (shown) {
        // The row lays out the visible groups that fit, and tells which go to the "⋯" menu (updateMenuRows)
        bool groupsChanged = false;
        for (const Group& g: groups) {
            const auto* group = std::get_if<StyleGroup>(&g.subject);
            const bool on = !group || std::find(st.groups.begin(), st.groups.end(), *group) != st.groups.end();
            if (gtk_widget_get_visible(g.row->widget) != on) {
                gtk_widget_set_visible(g.row->widget, on);
                groupsChanged = true;
            }
        }
        updateMenuRows();
        for (const auto& controls: allControls()) {
            for (const auto& sync: controls->syncers) {
                sync(st);
            }
        }
        if (wasShown && (groupsChanged || targetChanged)) {
            const int nextWidth = xoj_style_row_box_content_natural_width(XOJ_STYLE_ROW_BOX(row.get()));
            if (prevWidth > 0 && std::abs(nextWidth - prevWidth) > 1) {
                xoj_style_row_box_animate_width(XOJ_STYLE_ROW_BOX(row.get()), prevWidth, nextWidth);
            }
        }
    }
    syncing = false;
}

// ---------------------------------------------------------------------------------------------------------------------
// Groups
// ---------------------------------------------------------------------------------------------------------------------

std::string StyleBar::colorName(Color color) const {
    const Palette& p = palette();
    for (size_t i = 0; i < p.size(); ++i) {
        if (opaque(p.getColorAt(i).getColor()) == opaque(color)) {
            return p.getColorAt(i).getName();
        }
    }
    return Util::rgb_to_hex_string(color);
}

GtkWidget* StyleBar::newColorButton(const char* name, const char* tooltip,
                                    std::function<std::optional<Color>(const StyleBarState&)> current,
                                    std::function<void(Color)> picked) {
    GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    const auto grid = newPaletteGrid(current, nullptr);
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(grid->grid));

    GtkWidget* sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_add_css_class(sep, "style-bar-popover-sep");
    gtk_box_append(GTK_BOX(content), sep);

    GtkWidget* custom = gtk_button_new();
    gtk_widget_add_css_class(custom, "style-bar-action-btn");
    gtk_widget_set_focus_on_click(custom, false);
    gtk_widget_set_hexpand(custom, true);
    GtkWidget* customContent = hbox(6);
    gtk_widget_set_halign(customContent, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(customContent), gtk_image_new_from_icon_name("color-select-symbolic"));
    gtk_box_append(GTK_BOX(customContent), gtk_label_new(_("Custom Color…")));
    gtk_button_set_child(GTK_BUTTON(custom), customContent);
    gtk_widget_set_tooltip_text(custom, _("Pick any colour"));
    xoj::util::gtk::setAccessibleLabel(custom, _("Pick any colour"));
    gtk_box_append(GTK_BOX(content), custom);

    GtkStack* value = newValueStack();
    GtkWidget* popover = nullptr;
    GtkWidget* button = newMenuButton(content, tooltip, &popover);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(button), GTK_WIDGET(value));

    grid->picked = [popover, picked](Color c) {
        gtk_popover_popdown(GTK_POPOVER(popover));
        picked(c);
    };
    grid->rebuild();
    onClicked(custom, [this, popover, owner = std::weak_ptr(building), current, picked]() {
        gtk_popover_popdown(GTK_POPOVER(popover));
        chooseCustomColor(owner, current(last), picked);
    });
    building->on(popover, "show", [grid]() { grid->rebuild(); });

    // The dot shows the colour; it is recreated only when the colour changes
    auto shownColor = std::make_shared<std::optional<Color>>();
    building->syncers.emplace_back(
            [this, button, name = std::string(name), value, shownColor, current](const StyleBarState& st) {
                const std::optional<Color> c = current(st);
                xoj::util::gtk::setAccessibleNameAndValue(button, name, c ? colorName(*c) : _("Mixed"));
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

GtkWidget* StyleBar::buildStroke() {
    GtkWidget* group = hbox(4);
    if (building->placement == Placement::Row) {
        GtkWidget* cap = caption(_("Stroke"));
        gtk_box_append(GTK_BOX(group), cap);
        building->syncers.emplace_back([cap](const StyleBarState& st) {
            gtk_label_set_text(GTK_LABEL(cap), st.colorOnlyLabel ? _("Color") : _("Stroke"));
        });
    }
    gtk_box_append(GTK_BOX(group),
                   newColorButton(
                           _("Stroke colour"), _("Stroke colour"), [](const StyleBarState& st) { return st.color; },
                           [this](Color c) { apply(StyleEdit{.color = c}); }));
    return group;
}

GtkWidget* StyleBar::buildFill() {
    GtkWidget* group = hbox(4);
    addCaption(group, _("Fill"));

    // Adaptive popover content: one page for ShapeColor, one page for StrokeToggle
    GtkStack* popoverStack = GTK_STACK(gtk_stack_new());
    gtk_stack_set_transition_type(popoverStack, GTK_STACK_TRANSITION_TYPE_NONE);
    gtk_stack_set_hhomogeneous(popoverStack, false);
    gtk_stack_set_vhomogeneous(popoverStack, false);

    // ---- Trigger button stack
    GtkStack* value = newValueStack();
    {
        GtkWidget* b = hbox(6);
        gtk_box_append(GTK_BOX(b), preview::newNoFill());
        gtk_box_append(GTK_BOX(b), gtk_label_new(C_("fill", "None")));
        gtk_stack_add_named(value, b, "none");
    }
    GtkWidget* shapeColorBox = hbox(6);
    GtkWidget* shapeValueLabel = gtk_label_new("");
    gtk_widget_add_css_class(shapeValueLabel, "numeric");
    gtk_label_set_width_chars(GTK_LABEL(shapeValueLabel), 5);
    gtk_box_append(GTK_BOX(shapeColorBox), shapeValueLabel);
    gtk_stack_add_named(value, shapeColorBox, "color");

    {
        GtkWidget* b = hbox(6);
        gtk_box_append(GTK_BOX(b), preview::newHollowDot());
        gtk_box_append(GTK_BOX(b), gtk_label_new(C_("fill", "Off")));
        gtk_stack_add_named(value, b, "stroke-off");
    }
    GtkWidget* strokeColorBox = hbox(6);
    GtkWidget* strokeValueLabel = gtk_label_new("");
    gtk_widget_add_css_class(strokeValueLabel, "numeric");
    gtk_label_set_width_chars(GTK_LABEL(strokeValueLabel), 5);
    gtk_box_append(GTK_BOX(strokeColorBox), strokeValueLabel);
    gtk_stack_add_named(value, strokeColorBox, "stroke-on");

    // ---- ShapeColor panel
    GtkWidget* shapePanel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    const auto grid = newPaletteGrid(
            [](const StyleBarState& st) -> std::optional<Color> {
                return st.fill && *st.fill ? std::optional<Color>(**st.fill) : std::nullopt;
            },
            nullptr);
    gtk_box_append(GTK_BOX(shapePanel), GTK_WIDGET(grid->grid));

    GtkWidget* actionRow = hbox(6);
    gtk_box_set_homogeneous(GTK_BOX(actionRow), true);

    GtkWidget* none = newActionButton("styleBarNoFill", preview::newNoFill(16), _("No Fill"), _("No fill"));
    gtk_box_append(GTK_BOX(actionRow), none);

    GtkWidget* fillCustom = newActionButton("styleBarFillCustom", gtk_image_new_from_icon_name("color-select-symbolic"),
                                            _("Custom…"), _("Pick any fill colour"));
    gtk_box_append(GTK_BOX(actionRow), fillCustom);
    gtk_box_append(GTK_BOX(shapePanel), actionRow);

    GtkWidget* shapeSep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_add_css_class(shapeSep, "style-bar-popover-sep");
    gtk_box_append(GTK_BOX(shapePanel), shapeSep);

    OpacitySection shapeOpacity = buildOpacitySection(
            _("Fill opacity"),
            [shapeValueLabel](double v) {
                gtk_label_set_text(GTK_LABEL(shapeValueLabel), percentLabel(static_cast<int>(std::lround(v))).c_str());
            },
            [this](double v) {
                fillAlpha = static_cast<int>(std::lround(v * 255.0 / 100.0));
                const auto& fill = last.fill;
                if (last.kind == ContextKind::Tool || (fill && *fill)) {
                    apply(StyleEdit{.fillAlpha = static_cast<uint8_t>(fillAlpha)});
                }
            });
    const auto shapeSlider = shapeOpacity.slider;
    gtk_box_append(GTK_BOX(shapePanel), shapeOpacity.root);
    gtk_stack_add_named(popoverStack, shapePanel, "shape");

    // ---- StrokeToggle panel (Pen / Highlighter / Strokes)
    GtkWidget* strokePanel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    GtkWidget* filledRow = hbox(16);
    GtkWidget* filledLabel = gtk_label_new(_("Fill stroke"));
    gtk_widget_set_halign(filledLabel, GTK_ALIGN_START);
    gtk_widget_set_hexpand(filledLabel, true);
    gtk_widget_set_valign(filledLabel, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(filledLabel, "style-bar-switch-label");
    gtk_box_append(GTK_BOX(filledRow), filledLabel);

    GtkWidget* filledSwitch = gtk_switch_new();
    gtk_widget_set_name(filledSwitch, "styleBarStrokeFilled");
    gtk_widget_set_valign(filledSwitch, GTK_ALIGN_CENTER);
    gtk_widget_set_focus_on_click(filledSwitch, false);
    gtk_widget_set_tooltip_text(filledSwitch, _("Fill stroke with stroke colour"));
    xoj::util::gtk::setAccessibleLabel(filledSwitch, _("Fill stroke"));
    gtk_box_append(GTK_BOX(filledRow), filledSwitch);
    gtk_box_append(GTK_BOX(strokePanel), filledRow);

    GtkGesture* labelClick = gtk_gesture_click_new();
    g_signal_connect_object(labelClick, "released",
                            G_CALLBACK(+[](GtkGestureClick* g, int, double x, double y, gpointer d) {
                                auto* sw = GTK_SWITCH(d);
                                GtkWidget* label = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
                                if (gtk_widget_is_sensitive(GTK_WIDGET(sw)) && x >= 0 && y >= 0 &&
                                    x <= gtk_widget_get_width(label) && y <= gtk_widget_get_height(label)) {
                                    gtk_switch_set_active(sw, !gtk_switch_get_active(sw));
                                }
                            }),
                            filledSwitch, G_CONNECT_DEFAULT);
    gtk_widget_add_controller(filledLabel, GTK_EVENT_CONTROLLER(labelClick));

    GtkWidget* strokeSep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_add_css_class(strokeSep, "style-bar-popover-sep");
    gtk_box_append(GTK_BOX(strokePanel), strokeSep);

    OpacitySection strokeOpacity = buildOpacitySection(
            _("Stroke fill opacity"),
            [strokeValueLabel](double v) {
                gtk_label_set_text(GTK_LABEL(strokeValueLabel), percentLabel(static_cast<int>(std::lround(v))).c_str());
            },
            [this](double v) {
                const auto alpha = static_cast<uint8_t>(std::clamp(std::lround(v * 255.0 / 100.0), 0L, 255L));
                apply(StyleEdit{.strokeFillAlpha = alpha});
            });
    const auto strokeSlider = strokeOpacity.slider;
    gtk_widget_set_name(GTK_WIDGET(strokeSlider->range), "styleBarStrokeFillOpacity");
    gtk_box_append(GTK_BOX(strokePanel), strokeOpacity.root);
    gtk_stack_add_named(popoverStack, strokePanel, "stroke");

    GtkWidget* popover = nullptr;
    GtkWidget* button = newMenuButton(GTK_WIDGET(popoverStack), _("Fill"), &popover);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(button), GTK_WIDGET(value));
    gtk_box_append(GTK_BOX(group), button);

    // ---- Handlers
    onClicked(none, [this, popover, shapeSlider]() {
        std::optional<StyleEdit> keepOpacity;
        if (shapeSlider->pending) {
            fillAlpha = static_cast<int>(std::lround(*shapeSlider->pending * 255.0 / 100.0));
            shapeSlider->pending.reset();
            if (last.kind == ContextKind::Tool) {
                keepOpacity = StyleEdit{.fillAlpha = static_cast<uint8_t>(fillAlpha)};
            }
        }
        shapeSlider->pressed = false;
        gtk_popover_popdown(GTK_POPOVER(popover));
        if (keepOpacity) {
            apply(*keepOpacity);
        }
        apply(StyleEdit{.fill = std::optional<Color>()});
    });
    onClicked(fillCustom, [this, popover, owner = std::weak_ptr(building), shapeSlider]() {
        shapeSlider->finish();
        gtk_popover_popdown(GTK_POPOVER(popover));
        const std::optional<Color> initial =
                last.fill && *last.fill ? std::optional<Color>(opaque(**last.fill)) : last.color;
        chooseCustomColor(owner, initial, [this](Color c) {
            const auto& fill = last.fill;
            c.alpha = fill && *fill ? (*fill)->alpha : static_cast<uint8_t>(fillAlpha);
            apply(StyleEdit{.fill = std::optional<Color>(c)});
        });
    });
    grid->picked = [this, shapeSlider](Color c) {
        shapeSlider->flush();
        const auto& fill = last.fill;
        c.alpha = fill && *fill ? (*fill)->alpha : static_cast<uint8_t>(fillAlpha);
        apply(StyleEdit{.fill = std::optional<Color>(c)});
    };
    grid->rebuild();
    building->on(filledSwitch, "notify::active", [this, filledSwitch]() {
        apply(StyleEdit{.strokeFill = gtk_switch_get_active(GTK_SWITCH(filledSwitch)) != 0});
    });
    building->on(popover, "show", [this, grid]() {
        if (last.fillMode == FillMode::ShapeColor) {
            grid->rebuild();
        }
    });

    auto shownShapeColor = std::make_shared<std::optional<Color>>();
    auto shownStrokeColor = std::make_shared<std::optional<Color>>();
    building->syncers.emplace_back([this, button, popoverStack, value, none, shapeColorBox, shapeValueLabel,
                                    shapeOpacity, shapeSlider, shownShapeColor, filledSwitch, strokeColorBox,
                                    strokeValueLabel, strokeOpacity, strokeSlider,
                                    shownStrokeColor](const StyleBarState& st) {
        if (st.fillMode == FillMode::StrokeToggle) {
            gtk_stack_set_visible_child_name(popoverStack, "stroke");
            const bool isFilled = st.strokeFilled.value_or(false);
            if (gtk_switch_get_active(GTK_SWITCH(filledSwitch)) != isFilled) {
                gtk_switch_set_active(GTK_SWITCH(filledSwitch), isFilled);
            }
            const bool showSlider = st.strokeFilled.has_value() ? *st.strokeFilled : false;
            gtk_widget_set_sensitive(strokeOpacity.root, showSlider || !st.strokeFilled.has_value());
            if (!st.strokeFilled) {
                gtk_stack_set_visible_child_name(value, "mixed");
            } else if (*st.strokeFilled) {
                const Color c = st.color ? opaque(*st.color) : Colors::black;
                if (*shownStrokeColor != c) {
                    *shownStrokeColor = c;
                    if (GtkWidget* old = gtk_widget_get_first_child(strokeColorBox); old && old != strokeValueLabel) {
                        gtk_box_remove(GTK_BOX(strokeColorBox), old);
                    }
                    gtk_box_prepend(GTK_BOX(strokeColorBox), ColorIcon::newGtkImage(c, 16));
                }
                gtk_stack_set_visible_child_name(value, "stroke-on");
            } else {
                gtk_stack_set_visible_child_name(value, "stroke-off");
            }
            if (!strokeSlider->pressed && !strokeSlider->pending) {
                const int alpha = st.strokeFillAlpha.value_or(128);
                const int pct = static_cast<int>(std::lround(alpha * 100.0 / 255.0));
                const std::string text = percentLabel(pct);
                gtk_label_set_text(GTK_LABEL(strokeOpacity.valueLabel), text.c_str());
                gtk_label_set_text(GTK_LABEL(strokeValueLabel), text.c_str());
                strokeSlider->show(pct);
            }
            const std::string shown = !st.strokeFilled ? _("Mixed") :
                                      *st.strokeFilled ? gtk_label_get_text(GTK_LABEL(strokeValueLabel)) :
                                                         C_("fill", "Off");
            xoj::util::gtk::setAccessibleNameAndValue(button, _("Fill"), shown);
            return;
        }

        // ShapeColor mode (or None)
        gtk_stack_set_visible_child_name(popoverStack, "shape");
        const auto& fill = st.fill;
        setSelectedClass(none, fill && !*fill);
        gtk_widget_set_sensitive(shapeOpacity.root, fill.has_value());
        if (!fill) {
            gtk_stack_set_visible_child_name(value, "mixed");
            gtk_label_set_text(GTK_LABEL(shapeOpacity.valueLabel), MIXED);
            xoj::util::gtk::setAccessibleNameAndValue(button, _("Fill"), _("Mixed"));
            return;
        }
        int alpha = fillAlpha;
        if (*fill) {
            alpha = (*fill)->alpha;
            const Color c = opaque(**fill);
            if (*shownShapeColor != c) {
                *shownShapeColor = c;
                if (GtkWidget* old = gtk_widget_get_first_child(shapeColorBox); old && old != shapeValueLabel) {
                    gtk_box_remove(GTK_BOX(shapeColorBox), old);
                }
                gtk_box_prepend(GTK_BOX(shapeColorBox), ColorIcon::newGtkImage(c, 18));
            }
            gtk_stack_set_visible_child_name(value, "color");
        } else {
            gtk_stack_set_visible_child_name(value, "none");
        }
        if (!shapeSlider->pressed && !shapeSlider->pending) {
            const int pct = static_cast<int>(std::lround(alpha * 100.0 / 255.0));
            const std::string text = percentLabel(pct);
            gtk_label_set_text(GTK_LABEL(shapeOpacity.valueLabel), text.c_str());
            gtk_label_set_text(GTK_LABEL(shapeValueLabel), text.c_str());
            shapeSlider->show(pct);
        }
        xoj::util::gtk::setAccessibleNameAndValue(
                button, _("Fill"),
                *fill ? colorName(**fill) + ", " + gtk_label_get_text(GTK_LABEL(shapeValueLabel)) :
                        std::string(C_("fill", "None")));
    });
    return group;
}

GtkWidget* StyleBar::buildEraserMode() {
    GtkWidget* group = hbox(6);
    addCaption(group, _("Eraser"));
    auto spec = [](EraserType type, const char* label, const char* tooltip) {
        GtkWidget* l = gtk_label_new(label);
        return ToggleSpec{l, tooltip,
                          [type](const StyleBarState& st) { return st.eraserType && *st.eraserType == type; },
                          [type](const StyleBarState&) { return StyleEdit{.eraserType = type}; }};
    };
    std::vector<ToggleSpec> specs;
    specs.push_back(spec(ERASER_TYPE_DEFAULT, _("Standard"), _("Standard eraser")));
    specs.push_back(spec(ERASER_TYPE_WHITEOUT, _("Whiteout"), _("Whiteout eraser")));
    specs.push_back(spec(ERASER_TYPE_DELETE_STROKE, _("Delete stroke"), _("Delete entire stroke")));
    GtkWidget* toggles = buildToggles(std::move(specs));
    gtk_widget_add_css_class(toggles, "style-bar-text-toggles");
    gtk_box_append(GTK_BOX(group), toggles);
    return group;
}

GtkWidget* StyleBar::buildToggles(std::vector<ToggleSpec> specs) {
    GtkWidget* box = hbox(2);
    gtk_widget_add_css_class(box, "style-bar-segmented");
    GtkToggleButton* first = nullptr;
    auto buttons =
            std::make_shared<std::vector<std::pair<GtkToggleButton*, std::function<bool(const StyleBarState&)>>>>();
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
        auto isOn = spec.isOn;
        onToggled(b, [this, owner = std::weak_ptr(building), btn = GTK_TOGGLE_BUTTON(b), buttons,
                      edit = std::move(spec.edit), isOn = std::move(isOn)](bool active) {
            if (active) {
                apply(edit(last));
                return;
            }
            if (!isOn(last)) {
                return;
            }
            // Defer the restore so a normal switch from one grouped toggle to another finishes first.
            struct RestoreToggle {
                std::weak_ptr<Controls> owner;
                GtkToggleButton* btn;
                std::shared_ptr<std::vector<std::pair<GtkToggleButton*, std::function<bool(const StyleBarState&)>>>>
                        buttons;
                std::function<bool(const StyleBarState&)> isOn;
            };
            g_idle_add_full(
                    G_PRIORITY_DEFAULT_IDLE,
                    +[](gpointer data) -> gboolean {
                        auto* rt = static_cast<RestoreToggle*>(data);
                        const auto controls = rt->owner.lock();
                        if (!controls || !rt->isOn(controls->bar->last)) {
                            return G_SOURCE_REMOVE;
                        }
                        for (auto& [other, otherIsOn]: *rt->buttons) {
                            if (gtk_toggle_button_get_active(other)) {
                                return G_SOURCE_REMOVE;
                            }
                        }
                        controls->bar->syncing = true;
                        gtk_toggle_button_set_active(rt->btn, true);
                        controls->bar->syncing = false;
                        return G_SOURCE_REMOVE;
                    },
                    new RestoreToggle{owner, btn, buttons, isOn},
                    +[](gpointer data) { delete static_cast<RestoreToggle*>(data); });
        });
        buttons->emplace_back(GTK_TOGGLE_BUTTON(b), std::move(spec.isOn));
        if (spec.isUsable) {
            building->syncers.emplace_back([b, isUsable = std::move(spec.isUsable)](const StyleBarState& st) {
                gtk_widget_set_sensitive(b, isUsable(st));
            });
        }
    }
    building->syncers.emplace_back([buttons](const StyleBarState& st) {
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

GtkWidget* StyleBar::buildWidth() {
    GtkWidget* group = hbox(6);
    addCaption(group, _("Width"));
    auto spec = [](ToolSize size) {
        return ToggleSpec{xoj::toolbar::newSizeDot(size, SIZE_DOT_PIXELS), xoj::toolbar::toolSizeName(size),
                          [size](const StyleBarState& st) {
                              if (st.toolSize) {
                                  return *st.toolSize == size;
                              }
                              return st.width && st.widthTable && matchToolSize(*st.width, *st.widthTable) == size;
                          },
                          [size](const StyleBarState&) { return StyleEdit{.toolSize = size}; }};
    };
    std::vector<ToggleSpec> specs;
    for (int i = TOOL_SIZE_VERY_FINE; i <= TOOL_SIZE_VERY_THICK; ++i) {
        specs.push_back(spec(static_cast<ToolSize>(i)));
    }
    GtkWidget* toggles = buildToggles(std::move(specs));
    gtk_widget_add_css_class(toggles, "style-bar-width-toggles");
    gtk_box_append(GTK_BOX(group), toggles);
    return group;
}

GtkWidget* StyleBar::buildLineStyle() {
    auto spec = [](const char* style, const char* icon, const char* tooltip) {
        LineStyle ls = StrokeStyle::parseStyle(style);
        return ToggleSpec{gtk_image_new_from_icon_name(icon), tooltip,
                          [ls](const StyleBarState& st) { return st.lineStyle && *st.lineStyle == ls; },
                          [ls](const StyleBarState&) { return StyleEdit{.lineStyle = ls}; }};
    };
    std::vector<ToggleSpec> specs;
    specs.push_back(spec("plain", "xopp-line-style-plain", _("Solid")));
    specs.push_back(spec("dash", "xopp-line-style-dash", _("Dashed")));
    specs.push_back(spec("dashdot", "xopp-line-style-dash-dot", _("Dash-dot")));
    specs.push_back(spec("dot", "xopp-line-style-dot", _("Dotted")));
    GtkWidget* group = hbox(6);
    gtk_box_append(GTK_BOX(group), buildToggles(std::move(specs)));
    return group;
}

GtkWidget* StyleBar::buildDrawingMode() {
    auto spec = [](DrawingType dt, const char* icon, const char* tooltip) {
        return ToggleSpec{gtk_image_new_from_icon_name(icon), tooltip,
                          [dt](const StyleBarState& st) { return st.drawingType && *st.drawingType == dt; },
                          [dt](const StyleBarState&) { return StyleEdit{.drawingType = dt}; }};
    };
    std::vector<ToggleSpec> specs;
    specs.push_back(spec(DRAWING_TYPE_DEFAULT, "xopp-tool-pencil", _("Freehand drawing")));
    specs.push_back(spec(DRAWING_TYPE_COORDINATE_SYSTEM, "xopp-draw-coordinate-system", _("Draw Coordinate System")));
    specs.push_back(spec(DRAWING_TYPE_SPLINE, "xopp-draw-spline", _("Draw Spline")));
    specs.push_back(spec(DRAWING_TYPE_SHAPE_RECOGNIZER, "xopp-shape-recognizer", _("Shape Recognizer")));
    GtkWidget* toggles = buildToggles(std::move(specs));
    static constexpr const char* NAMES[] = {"styleBarDrawDefault", "styleBarDrawCoord", "styleBarDrawSpline",
                                            "styleBarDrawRecognizer"};
    GtkWidget* child = gtk_widget_get_first_child(toggles);
    for (const char* name: NAMES) {
        if (!child) {
            break;
        }
        gtk_widget_set_name(child, name);
        child = gtk_widget_get_next_sibling(child);
    }
    GtkWidget* group = hbox(6);
    gtk_box_append(GTK_BOX(group), toggles);
    return group;
}

GtkWidget* StyleBar::buildCorners() {
    auto spec = [](ShapeCorners c, const char* tooltip) {
        return ToggleSpec{preview::newCorners(c), tooltip,
                          [c](const StyleBarState& st) { return st.corners && *st.corners == c; },
                          [c](const StyleBarState&) { return StyleEdit{.corners = c}; }};
    };
    std::vector<ToggleSpec> specs;
    specs.push_back(spec(ShapeCorners::Sharp, _("Sharp corners")));
    specs.push_back(spec(ShapeCorners::Round, _("Round corners")));
    GtkWidget* group = hbox(6);
    gtk_box_append(GTK_BOX(group), buildToggles(std::move(specs)));
    return group;
}

GtkWidget* StyleBar::buildPath() {
    auto spec = [](PathMode m, const char* tooltip) {
        return ToggleSpec{preview::newPathMode(m), tooltip,
                          [m](const StyleBarState& st) { return st.pathMode && *st.pathMode == m; },
                          [m](const StyleBarState&) { return StyleEdit{.pathMode = m}; }};
    };
    std::vector<ToggleSpec> specs;
    specs.push_back(spec(PathMode::Sharp, _("Sharp path")));
    specs.push_back(spec(PathMode::Curved, _("Curved path")));
    GtkWidget* group = hbox(6);
    gtk_box_append(GTK_BOX(group), buildToggles(std::move(specs)));
    return group;
}

GtkWidget* StyleBar::buildHeads() {
    GtkWidget* group = hbox(6);

    // One menu button: its value shows the current head, its popover lists `choices`
    auto headButton = [this](const char* tooltip, bool atStart, std::vector<ArrowHead> choices,
                             std::function<StyleEdit(ArrowHead)> edit, GtkStack** valueOut,
                             std::function<std::optional<ArrowHead>(const StyleBarState&)> shownHead) {
        GtkWidget* list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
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
            gtk_widget_add_css_class(item, "style-bar-item");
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
        building->syncers.emplace_back([button, name = std::string(tooltip), shownHead](const StyleBarState& st) {
            const std::optional<ArrowHead> h = shownHead(st);
            xoj::util::gtk::setAccessibleNameAndValue(button, name, h ? headLabel(*h) : _("Mixed"));
        });
        return button;
    };
    const std::vector<ArrowHead> all = {ArrowHead::None, ArrowHead::Arrow, ArrowHead::Triangle, ArrowHead::Dot,
                                        ArrowHead::Bar};

    GtkWidget* selectionBox = hbox(6);
    addCaption(selectionBox, _("Heads"));
    GtkStack* startValue = nullptr;
    GtkStack* endValue = nullptr;
    gtk_box_append(GTK_BOX(selectionBox),
                   headButton(
                           _("Start head"), true, all, [](ArrowHead h) { return StyleEdit{.startHead = h}; },
                           &startValue, [](const StyleBarState& st) { return st.startHead; }));
    gtk_box_append(GTK_BOX(selectionBox),
                   headButton(
                           _("End head"), false, all, [](ArrowHead h) { return StyleEdit{.endHead = h}; }, &endValue,
                           [](const StyleBarState& st) { return st.endHead; }));
    gtk_box_append(GTK_BOX(group), selectionBox);

    // The Shape tool has one head style, drawn wherever its kind has a head
    GtkWidget* toolBox = hbox(6);
    addCaption(toolBox, _("Head"));
    GtkStack* toolValue = nullptr;
    gtk_box_append(GTK_BOX(toolBox), headButton(
                                             _("Arrow head"), false, {all.begin() + 1, all.end()},
                                             [](ArrowHead h) { return StyleEdit{.endHead = h}; }, &toolValue,
                                             [](const StyleBarState& st) { return st.toolHeadStyle; }));
    gtk_box_append(GTK_BOX(group), toolBox);

    building->syncers.emplace_back([selectionBox, toolBox, startValue, endValue, toolValue](const StyleBarState& st) {
        const bool tool = st.kind == ContextKind::Tool;
        gtk_widget_set_visible(selectionBox, !tool);
        gtk_widget_set_visible(toolBox, tool);
        auto show = [](GtkStack* stack, const std::optional<ArrowHead>& h) {
            gtk_stack_set_visible_child_name(stack, h ? headName(*h) : "mixed");
        };
        show(startValue, st.startHead);
        show(endValue, st.endHead);
        show(toolValue, st.toolHeadStyle);
    });
    return group;
}

GtkWidget* StyleBar::buildFont() {
    GtkWidget* group = hbox(6);
    addCaption(group, _("Font"));

    // Font family button (hidden when !showFontFamily, e.g. non-editing labeled shape selection)
    GtkWidget* familyButton = gtk_button_new();
    gtk_widget_set_name(familyButton, "styleBarFontFamily");
    gtk_widget_set_focus_on_click(familyButton, false);
    gtk_widget_set_tooltip_text(familyButton, _("Font family"));
    xoj::util::gtk::setAccessibleLabel(familyButton, _("Font family"));
    GtkWidget* familyContent = hbox(4);
    GtkWidget* familyLabel = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(familyLabel), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(familyLabel), FONT_FAMILY_MAX_CHARS);
    gtk_label_set_xalign(GTK_LABEL(familyLabel), 0);
    gtk_box_append(GTK_BOX(familyContent), familyLabel);
    GtkWidget* familyArrow = gtk_image_new_from_icon_name("pan-down-symbolic");
    gtk_widget_add_css_class(familyArrow, "style-bar-dropdown-arrow");
    gtk_box_append(GTK_BOX(familyContent), familyArrow);
    gtk_button_set_child(GTK_BUTTON(familyButton), familyContent);
    gtk_box_append(GTK_BOX(group), familyButton);

    onClicked(familyButton, [this, owner = std::weak_ptr(building)]() { chooseFontFamily(owner, last.fontFamily); });

    // Segmented size stepper: [ −  12 pt ▾  + ]
    GtkWidget* stepper = hbox(2);
    gtk_widget_add_css_class(stepper, "style-bar-segmented");

    GtkWidget* decButton = gtk_button_new_from_icon_name("list-remove-symbolic");
    gtk_widget_set_name(decButton, "styleBarFontSizeDec");
    gtk_widget_set_focus_on_click(decButton, false);
    gtk_widget_set_tooltip_text(decButton, _("Decrease font size"));
    xoj::util::gtk::setAccessibleLabel(decButton, _("Decrease font size"));
    onClicked(decButton, [this]() { apply(StyleEdit{.fontSizeDelta = -1.0}); });
    gtk_box_append(GTK_BOX(stepper), decButton);

    GtkWidget* sizeList = gtk_grid_new();
    gtk_widget_add_css_class(sizeList, "style-bar-size-grid");
    gtk_grid_set_row_spacing(GTK_GRID(sizeList), 4);
    gtk_grid_set_column_spacing(GTK_GRID(sizeList), 4);
    gtk_widget_set_halign(sizeList, GTK_ALIGN_CENTER);
    GtkWidget* sizePopover = nullptr;
    GtkWidget* sizeButton = newMenuButton(sizeList, _("Font size"), &sizePopover);
    gtk_widget_set_name(sizeButton, "styleBarFontSize");
    GtkWidget* sizeValue = gtk_label_new("");
    gtk_widget_add_css_class(sizeValue, "numeric");
    gtk_label_set_width_chars(GTK_LABEL(sizeValue), 4);
    gtk_label_set_xalign(GTK_LABEL(sizeValue), 1);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(sizeButton), sizeValue);
    gtk_box_append(GTK_BOX(stepper), sizeButton);

    auto items = std::make_shared<std::vector<std::pair<GtkWidget*, int>>>();
    constexpr int SIZE_COLUMNS = 4;
    int position = 0;
    for (const int size: xoj::font::FONT_SIZE_STEPS) {
        GtkWidget* item = gtk_button_new_with_label(std::to_string(size).c_str());
        gtk_widget_add_css_class(item, "flat");
        gtk_widget_add_css_class(item, "style-bar-item");
        gtk_widget_set_focus_on_click(item, false);
        const std::string name = FS(_F("{1} pt") % size);
        gtk_widget_set_tooltip_text(item, name.c_str());
        xoj::util::gtk::setAccessibleLabel(item, name.c_str());
        gtk_grid_attach(GTK_GRID(sizeList), item, position % SIZE_COLUMNS, position / SIZE_COLUMNS, 1, 1);
        ++position;
        onClicked(item, [this, sizePopover, size]() {
            gtk_popover_popdown(GTK_POPOVER(sizePopover));
            apply(StyleEdit{.fontSize = static_cast<double>(size)});
        });
        items->emplace_back(item, size);
    }

    GtkWidget* incButton = gtk_button_new_from_icon_name("list-add-symbolic");
    gtk_widget_set_name(incButton, "styleBarFontSizeInc");
    gtk_widget_set_focus_on_click(incButton, false);
    gtk_widget_set_tooltip_text(incButton, _("Increase font size"));
    xoj::util::gtk::setAccessibleLabel(incButton, _("Increase font size"));
    onClicked(incButton, [this]() { apply(StyleEdit{.fontSizeDelta = 1.0}); });
    gtk_box_append(GTK_BOX(stepper), incButton);

    gtk_box_append(GTK_BOX(group), stepper);

    building->syncers.emplace_back([familyButton, familyLabel, sizeButton, sizeValue, items](const StyleBarState& st) {
        gtk_widget_set_visible(familyButton, st.showFontFamily);
        if (st.showFontFamily) {
            if (st.fontFamily) {
                gtk_label_set_text(GTK_LABEL(familyLabel), st.fontFamily->c_str());
                gtk_widget_set_tooltip_text(familyButton, st.fontFamily->c_str());
            } else {
                gtk_label_set_text(GTK_LABEL(familyLabel), MIXED);
                gtk_widget_set_tooltip_text(familyButton, _("Font family"));
            }
            xoj::util::gtk::setAccessibleNameAndValue(familyButton, _("Font family"),
                                                      st.fontFamily ? *st.fontFamily : std::string(_("Mixed")));
        }
        const std::optional<double>& size = st.fontSize;
        if (size) {
            gchar* text = g_strdup_printf("%g pt", *size);
            gtk_label_set_text(GTK_LABEL(sizeValue), text);
            xoj::util::gtk::setAccessibleNameAndValue(sizeButton, _("Font size"), text);
            g_free(text);
        } else {
            gtk_label_set_text(GTK_LABEL(sizeValue), MIXED);
            xoj::util::gtk::setAccessibleNameAndValue(sizeButton, _("Font size"), _("Mixed"));
        }
        for (auto& [item, value]: *items) {
            setSelectedClass(item, size && std::abs(*size - value) < 1e-6);
        }
    });
    return group;
}

GtkWidget* StyleBar::buildTextStyle() {
    GtkWidget* group = hbox(6);
    GtkWidget* tray = hbox(2);
    gtk_widget_add_css_class(tray, "style-bar-segmented");

    struct AttrSpec {
        const char* name;
        const char* icon;
        std::string tooltip;
        std::function<std::optional<bool>(const StyleBarState&)> get;
        std::function<StyleEdit(bool)> edit;
    };
    const auto withKeys = [](TextEditor::Command command) {
        const auto shortcut = TextEditor::shortcut(command);
        return std::string(shortcut.description) + " (" + shortcut.keys + ")";
    };
    std::vector<AttrSpec> attrs = {
            {"styleBarBold", "format-text-bold-symbolic", withKeys(TextEditor::Command::BOLD),
             [](const StyleBarState& st) { return st.textBold; }, [](bool v) { return StyleEdit{.bold = v}; }},
            {"styleBarItalic", "format-text-italic-symbolic", withKeys(TextEditor::Command::ITALIC),
             [](const StyleBarState& st) { return st.textItalic; }, [](bool v) { return StyleEdit{.italic = v}; }},
            {"styleBarUnderline", "format-text-underline-symbolic", withKeys(TextEditor::Command::UNDERLINE),
             [](const StyleBarState& st) { return st.textUnderline; },
             [](bool v) { return StyleEdit{.underline = v}; }},
            {"styleBarStrikethrough", "format-text-strikethrough-symbolic",
             withKeys(TextEditor::Command::STRIKETHROUGH), [](const StyleBarState& st) { return st.textStrikethrough; },
             [](bool v) { return StyleEdit{.strikethrough = v}; }},
            {"styleBarSuperscript", "xopp-format-text-superscript", _("Superscript"),
             [](const StyleBarState& st) { return st.textSuperscript; },
             [](bool v) { return StyleEdit{.superscript = v}; }},
            {"styleBarSubscript", "xopp-format-text-subscript", _("Subscript"),
             [](const StyleBarState& st) { return st.textSubscript; },
             [](bool v) { return StyleEdit{.subscript = v}; }},
    };

    auto buttons = std::make_shared<
            std::vector<std::pair<GtkToggleButton*, std::function<std::optional<bool>(const StyleBarState&)>>>>();
    for (auto& a: attrs) {
        GtkWidget* b = gtk_toggle_button_new();
        gtk_widget_set_name(b, a.name);
        gtk_button_set_child(GTK_BUTTON(b), gtk_image_new_from_icon_name(a.icon));
        gtk_widget_set_tooltip_text(b, a.tooltip.c_str());
        xoj::util::gtk::setAccessibleLabel(b, a.tooltip.c_str());
        gtk_widget_set_focus_on_click(b, false);
        gtk_box_append(GTK_BOX(tray), b);
        onToggled(b, [this, edit = a.edit](bool active) { apply(edit(active)); });
        buttons->emplace_back(GTK_TOGGLE_BUTTON(b), std::move(a.get));
    }
    gtk_box_append(GTK_BOX(group), tray);

    building->syncers.emplace_back([buttons](const StyleBarState& st) {
        for (auto& [b, get]: *buttons) {
            const std::optional<bool> v = get(st);
            const bool active = v.has_value() && *v;
            if (gtk_toggle_button_get_active(b) != active) {
                gtk_toggle_button_set_active(b, active);
            }
        }
    });
    return group;
}

GtkWidget* StyleBar::buildTextColor() {
    GtkWidget* group = hbox(6);
    GtkWidget* colorButton = newColorButton(
            _("Text colour"), _("Text colour"), [](const StyleBarState& st) { return st.textColor; },
            [this](Color c) { apply(StyleEdit{.textColor = c}); });
    gtk_widget_set_name(colorButton, "styleBarTextColor");
    gtk_box_append(GTK_BOX(group), colorButton);

    GtkWidget* highlight = newHighlightControl();
    gtk_box_append(GTK_BOX(group), highlight);
    building->syncers.emplace_back(
            [highlight](const StyleBarState& st) { gtk_widget_set_visible(highlight, st.showTextHighlight); });
    return group;
}

GtkWidget* StyleBar::newHighlightControl() {
    const auto edit = [](std::optional<Color> c) {
        // Fully transparent is no highlight, and never the colour used last
        return StyleEdit{.textHighlight = c && c->alpha != 0 ? c : std::nullopt};
    };
    const auto currentColor = [](const StyleBarState& st) { return st.textHighlight.value_or(std::nullopt); };

    GtkWidget* tray = hbox(2);
    gtk_widget_add_css_class(tray, "style-bar-segmented");

    // ---- On/off, in the colour of the text or, without a highlight, the one used last
    GtkWidget* toggle = gtk_toggle_button_new();
    gtk_widget_set_name(toggle, "styleBarHighlight");
    const auto shortcut = TextEditor::shortcut(TextEditor::Command::HIGHLIGHT);
    const std::string tooltip = std::string(shortcut.description) + " (" + shortcut.keys + ")";
    gtk_widget_set_tooltip_text(toggle, tooltip.c_str());
    xoj::util::gtk::setAccessibleLabel(toggle, tooltip.c_str());
    gtk_widget_set_focus_on_click(toggle, false);
    GtkStack* value = newValueStack();
    gtk_button_set_child(GTK_BUTTON(toggle), GTK_WIDGET(value));
    gtk_box_append(GTK_BOX(tray), toggle);
    onToggled(toggle, [this, edit](bool active) {
        apply(edit(active ? std::optional(last.lastTextHighlight) : std::nullopt));
    });

    // ---- The colours
    GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    const auto presetColors = []() {
        std::vector<Swatch> colors;
        for (const auto& preset: xoj::highlight::presets()) {
            colors.push_back({preset.color, _(preset.label)});
        }
        return colors;
    };
    const auto grid = newSwatchGrid(currentColor, nullptr, presetColors,
                                    static_cast<int>(xoj::highlight::presets().size()));  // one row
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(grid->grid));
    GtkWidget* actionRow = hbox(6);
    gtk_box_set_homogeneous(GTK_BOX(actionRow), true);
    GtkWidget* none =
            newActionButton("styleBarNoHighlight", preview::newNoFill(16), C_("highlight", "None"), _("No highlight"));
    gtk_box_append(GTK_BOX(actionRow), none);
    GtkWidget* custom =
            newActionButton("styleBarHighlightCustom", gtk_image_new_from_icon_name("color-select-symbolic"),
                            _("Custom…"), _("Pick any highlight color"));
    gtk_box_append(GTK_BOX(actionRow), custom);
    gtk_box_append(GTK_BOX(content), actionRow);

    GtkWidget* popover = nullptr;
    GtkWidget* arrow = newMenuButton(content, _("Highlight colors"), &popover);
    gtk_widget_set_name(arrow, "styleBarHighlightColors");
    gtk_box_append(GTK_BOX(tray), arrow);

    grid->picked = [this, popover, edit](Color c) {
        gtk_popover_popdown(GTK_POPOVER(popover));
        c.alpha = xoj::highlight::TEXT_ALPHA;
        apply(edit(c));
    };
    grid->rebuild();
    onClicked(none, [this, popover, edit]() {
        gtk_popover_popdown(GTK_POPOVER(popover));
        apply(edit(std::nullopt));
    });
    onClicked(custom, [this, popover, owner = std::weak_ptr(building), edit, currentColor]() {
        gtk_popover_popdown(GTK_POPOVER(popover));
        chooseCustomColor(
                owner, currentColor(last).value_or(last.lastTextHighlight), [this, edit](Color c) { apply(edit(c)); },
                true);
    });

    auto shownColor = std::make_shared<std::optional<Color>>();
    building->syncers.emplace_back(
            [this, toggle, arrow, value, none, shownColor, currentColor](const StyleBarState& st) {
                const std::optional<Color> current = currentColor(st);
                xoj::util::gtk::setAccessibleNameAndValue(arrow, _("Highlight colors"),
                                                          !st.textHighlight ? std::string(_("Mixed")) :
                                                          current           ? colorName(*current) :
                                                                              std::string(C_("highlight", "None")));
                const Color c = opaque(current.value_or(st.lastTextHighlight));
                if (*shownColor != c) {
                    *shownColor = c;
                    if (GtkWidget* old = gtk_stack_get_child_by_name(value, "chip")) {
                        gtk_stack_remove(value, old);
                    }
                    gtk_stack_add_named(value, preview::newHighlight(c), "chip");
                }
                gtk_stack_set_visible_child_name(value, st.textHighlight ? "chip" : "mixed");
                setSelectedClass(none, st.textHighlight && !current);
                if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(toggle)) != current.has_value()) {
                    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(toggle), current.has_value());
                }
            });
    return tray;
}

GtkWidget* StyleBar::buildTextAlign() {
    GtkWidget* group = hbox(6);
    auto isJustified = [](const StyleBarState& st) {
        return st.showTextJustify && st.textJustify.has_value() && *st.textJustify;
    };
    auto align = [isJustified](TextAlignment::Value a, const char* icon, const char* tooltip) {
        return ToggleSpec{gtk_image_new_from_icon_name(icon), tooltip,
                          [a, isJustified](const StyleBarState& st) {
                              if (isJustified(st)) {
                                  return false;
                              }
                              if (st.showTextJustify && !st.textJustify.has_value()) {
                                  return false;
                              }
                              return st.textAlignment.has_value() && *st.textAlignment == a;
                          },
                          [a](const StyleBarState& st) {
                              return StyleEdit{
                                      .textAlignment = a,
                                      .textJustify = st.showTextJustify ? std::optional<bool>(false) : std::nullopt};
                          }};
    };
    std::vector<ToggleSpec> alignments;
    alignments.push_back(align(TextAlignment::LEFT, "format-justify-left-symbolic", _("Align text to the left")));
    alignments.push_back(align(TextAlignment::CENTER, "format-justify-center-symbolic", _("Center text")));
    alignments.push_back(align(TextAlignment::RIGHT, "format-justify-right-symbolic", _("Align text to the right")));
    alignments.push_back(ToggleSpec{gtk_image_new_from_icon_name("format-justify-fill-symbolic"), _("Justify text"),
                                    isJustified, [](const StyleBarState&) { return StyleEdit{.textJustify = true}; }});
    GtkWidget* alignBox = buildToggles(std::move(alignments));
    gtk_widget_set_name(alignBox, "styleBarTextAlignment");

    // The 4th toggle is Justify: hidden when !showTextJustify
    GtkWidget* justify = gtk_widget_get_last_child(alignBox);
    gtk_widget_set_name(justify, "styleBarTextJustify");

    gtk_box_append(GTK_BOX(group), alignBox);

    building->syncers.emplace_back(
            [justify](const StyleBarState& st) { gtk_widget_set_visible(justify, st.showTextJustify); });
    return group;
}

GtkWidget* StyleBar::buildOpacity() {
    GtkWidget* group = hbox(4);
    addCaption(group, _("Opacity"));

    GtkWidget* label = gtk_label_new("");
    gtk_widget_add_css_class(label, "numeric");
    gtk_label_set_width_chars(GTK_LABEL(label), 5);

    OpacitySection opacity = buildOpacitySection(
            _("Opacity"),
            [label](double v) {
                gtk_label_set_text(GTK_LABEL(label), percentLabel(static_cast<int>(std::lround(v))).c_str());
            },
            [this](double v) { apply(StyleEdit{.opacity = v / 100.0}); });
    const auto slider = opacity.slider;

    GtkWidget* popover = nullptr;
    GtkWidget* button = newMenuButton(opacity.root, _("Opacity"), &popover);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(button), label);
    gtk_box_append(GTK_BOX(group), button);

    building->syncers.emplace_back([button, label, opacity, slider](const StyleBarState& st) {
        if (slider->pressed || slider->pending) {
            return;
        }
        if (!st.opacity) {
            gtk_label_set_text(GTK_LABEL(label), MIXED);
            gtk_label_set_text(GTK_LABEL(opacity.valueLabel), MIXED);
            xoj::util::gtk::setAccessibleNameAndValue(button, _("Opacity"), _("Mixed"));
            return;
        }
        const int pct = percent(*st.opacity);
        const std::string text = percentLabel(pct);
        gtk_label_set_text(GTK_LABEL(label), text.c_str());
        gtk_label_set_text(GTK_LABEL(opacity.valueLabel), text.c_str());
        xoj::util::gtk::setAccessibleNameAndValue(button, _("Opacity"), text);
        slider->show(pct);
    });
    return group;
}

GtkWidget* StyleBar::buildLink() {
    GtkWidget* group = hbox(6);
    // Not a toggle button: a click opens the editor of the link, and whether there is a link is up to that
    GtkWidget* button = gtk_button_new_from_icon_name("xopp-tool-link");
    gtk_widget_add_css_class(button, "style-bar-link");
    gtk_widget_set_focus_on_click(button, false);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(button), "win.edit-link");
    onClicked(button, [this]() { gtk_popover_popdown(morePopover); });
    building->syncers.push_back([button](const StyleBarState& st) {
        const bool linked = !st.link || *st.link;  // all of them, or some
        if (linked) {
            gtk_widget_set_state_flags(button, GTK_STATE_FLAG_CHECKED, false);
        } else {
            gtk_widget_unset_state_flags(button, GTK_STATE_FLAG_CHECKED);
        }
        const char* tooltip =
                !st.link ? (st.kind == ContextKind::TextEditor ? _("The words have different links (Ctrl+Shift+K)") :
                                                                 _("The objects have different links (Ctrl+Shift+K)")) :
                *st.link ? _("Change Link (Ctrl+Shift+K)") :
                           _("Add Link (Ctrl+Shift+K)");
        gtk_widget_set_tooltip_text(button, tooltip);
        xoj::util::gtk::setAccessibleLabel(button, tooltip);
    });
    gtk_box_append(GTK_BOX(group), button);
    return group;
}

GtkWidget* StyleBar::newAlignPanel() {
    using xoj::align::AlignCommand;
    using xoj::align::AlignEdge;
    using xoj::align::AlignTo;
    using xoj::align::SpaceAxis;

    const auto allows = [](const StyleBarState& st, const AlignCommand& command) {
        return st.align && st.align->allows(command);
    };
    GtkGrid* grid = GTK_GRID(gtk_grid_new());
    gtk_grid_set_row_spacing(grid, 8);
    gtk_grid_set_column_spacing(grid, 12);
    auto addRow = [grid, row = 0](const char* title, GtkWidget* controls) mutable {
        GtkWidget* l = gtk_label_new(title);
        gtk_widget_add_css_class(l, "dim-label");
        gtk_label_set_xalign(GTK_LABEL(l), 0);
        gtk_grid_attach(grid, l, 0, row, 1, 1);
        gtk_widget_set_halign(controls, GTK_ALIGN_START);
        gtk_grid_attach(grid, controls, 1, row, 1, 1);
        ++row;
    };

    struct ButtonSpec {
        AlignCommand command;
        const char* icon;
        const char* tooltip;
        const char* needs = nullptr;  ///< Said while it cannot be used, if that is not clear from the notes
    };
    const auto newTray = [this, allows](std::vector<ButtonSpec> specs) {
        GtkWidget* tray = hbox(2);
        gtk_widget_add_css_class(tray, "style-bar-segmented");
        for (const ButtonSpec& spec: specs) {
            GtkWidget* b = gtk_button_new_from_icon_name(spec.icon);
            gtk_widget_set_focus_on_click(b, false);
            xoj::util::gtk::setAccessibleLabel(b, spec.tooltip);
            onClicked(b, [this, command = spec.command]() { apply(StyleEdit{.align = command}); });
            gtk_box_append(GTK_BOX(tray), b);
            building->syncers.emplace_back([b, spec, allows](const StyleBarState& st) {
                const bool usable = allows(st, spec.command);
                gtk_widget_set_sensitive(b, usable);
                const std::string tooltip =
                        usable || !spec.needs ? spec.tooltip : std::string(spec.tooltip) + "\n" + spec.needs;
                gtk_widget_set_tooltip_text(b, tooltip.c_str());
            });
        }
        return tray;
    };

    GtkWidget* edges = hbox(8);
    gtk_box_append(GTK_BOX(edges),
                   newTray({{AlignEdge::LEFT, "xopp-align-left-symbolic", _("Align Left (Alt+A)")},
                            {AlignEdge::CENTER, "xopp-align-center-symbolic", _("Align Center (Alt+H)")},
                            {AlignEdge::RIGHT, "xopp-align-right-symbolic", _("Align Right (Alt+D)")}}));
    gtk_box_append(GTK_BOX(edges),
                   newTray({{AlignEdge::TOP, "xopp-align-top-symbolic", _("Align Top (Alt+W)")},
                            {AlignEdge::MIDDLE, "xopp-align-middle-symbolic", _("Align Middle (Alt+V)")},
                            {AlignEdge::BOTTOM, "xopp-align-bottom-symbolic", _("Align Bottom (Alt+S)")}}));
    gtk_box_append(GTK_BOX(edges),
                   newTray({{AlignEdge::BOTH, "xopp-align-both-symbolic", _("Center on Both Axes (Alt+B)")}}));
    addRow(_("Align"), edges);

    addRow(_("Space evenly"), newTray({{SpaceAxis::ACROSS, "xopp-space-across-symbolic",
                                        _("Space Evenly Across (Alt+Shift+H)"), _("Needs three objects")},
                                       {SpaceAxis::DOWN, "xopp-space-down-symbolic",
                                        _("Space Evenly Down (Alt+Shift+V)"), _("Needs three objects")}}));

    const auto target = [allows](AlignTo to, const char* label, const char* tooltip) {
        return ToggleSpec{gtk_label_new(label), tooltip,
                          [to, allows](const StyleBarState& st) { return allows(st, to) && st.align->target == to; },
                          [to](const StyleBarState&) { return StyleEdit{.align = to}; },
                          [to, allows](const StyleBarState& st) { return allows(st, to); }};
    };
    std::vector<ToggleSpec> targets;
    targets.push_back(target(AlignTo::SELECTION, C_("align to", "Selection"), _("Align to Selection")));
    targets.push_back(target(AlignTo::CHOSEN, C_("align to", "Chosen object"), _("Align to Chosen Object")));
    targets.push_back(target(AlignTo::PAGE, C_("align to", "Page"), _("Align to Page")));
    GtkWidget* targetTray = buildToggles(std::move(targets));
    gtk_widget_add_css_class(targetTray, "style-bar-text-toggles");
    addRow(_("Align to"), targetTray);

    GtkWidget* notes = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_name(notes, "styleBarAlignNotes");
    GtkWidget* sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_add_css_class(sep, "style-bar-popover-sep");
    gtk_box_append(GTK_BOX(notes), sep);
    GtkWidget* text = caption("");
    gtk_label_set_xalign(GTK_LABEL(text), 0);
    gtk_label_set_wrap(GTK_LABEL(text), true);
    gtk_label_set_max_width_chars(GTK_LABEL(text), 40);
    gtk_box_append(GTK_BOX(notes), text);
    building->syncers.emplace_back([notes, text](const StyleBarState& st) {
        std::string lines;
        for (const std::string& note: st.align ? st.align->notes : std::vector<std::string>{}) {
            lines += (lines.empty() ? "" : "\n") + note;
        }
        gtk_label_set_text(GTK_LABEL(text), lines.c_str());
        gtk_widget_set_visible(notes, !lines.empty());
    });

    GtkWidget* panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_box_append(GTK_BOX(panel), GTK_WIDGET(grid));
    gtk_box_append(GTK_BOX(panel), notes);
    return panel;
}

GtkWidget* StyleBar::buildAlign() {
    GtkWidget* group = hbox(6);
    GtkWidget* popover = nullptr;
    GtkWidget* button = newMenuButton(newAlignPanel(), _("Align"), &popover);
    if (building->placement == Placement::Row) {
        // One clicks on the canvas to choose what the others line up with. From the "⋯" menu that closes the menu, and
        // this with it.
        keepOpenOverCanvas(GTK_POPOVER(popover));
    }
    gtk_menu_button_set_child(GTK_MENU_BUTTON(button), gtk_image_new_from_icon_name("xopp-align-left-symbolic"));
    gtk_box_append(GTK_BOX(group), button);
    return group;
}

GtkWidget* StyleBar::buildOrder() {
    GtkWidget* group = hbox(6);
    GtkWidget* tray = hbox(2);
    gtk_widget_add_css_class(tray, "style-bar-segmented");
    auto button = [this, tray](const char* icon, const char* tooltip, OrderChange change) {
        GtkWidget* b = gtk_button_new_from_icon_name(icon);
        gtk_widget_set_tooltip_text(b, tooltip);
        xoj::util::gtk::setAccessibleLabel(b, tooltip);
        gtk_widget_set_focus_on_click(b, false);
        onClicked(b, [this, change]() { apply(StyleEdit{.order = change}); });
        gtk_box_append(GTK_BOX(tray), b);
    };
    button("go-top-symbolic", _("Bring to Front (Ctrl+})"), OrderChange::BringToFront);
    button("go-up-symbolic", _("Bring Forward (Ctrl+])"), OrderChange::BringForward);
    button("go-down-symbolic", _("Send Backward (Ctrl+[)"), OrderChange::SendBackward);
    button("go-bottom-symbolic", _("Send to Back (Ctrl+{)"), OrderChange::SendToBack);
    gtk_box_append(GTK_BOX(group), tray);
    return group;
}

// ---------------------------------------------------------------------------------------------------------------------
// Custom colour & Font family dialogs
// ---------------------------------------------------------------------------------------------------------------------

void StyleBar::chooseCustomColor(const std::weak_ptr<Controls>& owner, std::optional<Color> initialColor,
                                 std::function<void(Color)> picked, bool withAlpha) {
    const auto controls = owner.lock();
    if (!controls) {
        return;
    }
    xoj::util::GObjectSPtr<GtkColorDialog> dlg(gtk_color_dialog_new(), xoj::util::adopt);
    gtk_color_dialog_set_title(dlg.get(), _("Select color"));
    gtk_color_dialog_set_modal(dlg.get(), true);
    gtk_color_dialog_set_with_alpha(dlg.get(), withAlpha);

    struct DialogState {
        std::weak_ptr<Controls> owner;
        ContextKind kind;
        size_t targetKey;
        std::function<void(Color)> picked;
        bool withAlpha;
    };

    const Color start = initialColor.value_or(Colors::black);
    GdkRGBA initial = withAlpha ? Util::argb_to_GdkRGBA(start) : Util::rgb_to_GdkRGBA(start);
    GtkRoot* root = gtk_widget_get_root(GTK_WIDGET(revealer));
    gtk_color_dialog_choose_rgba(
            dlg.get(), GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : nullptr, &initial, controls->newDialog(),
            +[](GObject* src, GAsyncResult* res, gpointer data) {
                std::unique_ptr<DialogState> st(static_cast<DialogState*>(data));
                xoj::util::GErrorGuard err{};
                GdkRGBA* chosen =
                        gtk_color_dialog_choose_rgba_finish(GTK_COLOR_DIALOG(src), res, xoj::util::out_ptr(err));
                if (!chosen) {
                    return;
                }
                const Color c = st->withAlpha ? Util::GdkRGBA_to_argb(*chosen) : Util::GdkRGBA_to_rgb(*chosen);
                gdk_rgba_free(chosen);
                const auto held = st->owner.lock();
                if (!held) {
                    return;
                }
                StyleBar* self = held->bar;
                const StyleBarState now = self->source->state();
                if (now.kind == st->kind && now.targetKey == st->targetKey) {
                    st->picked(c);
                }
            },
            new DialogState{owner, last.kind, last.targetKey, std::move(picked), withAlpha});
}

void StyleBar::chooseFontFamily(const std::weak_ptr<Controls>& owner, std::optional<std::string> initialFamily) {
    const auto controls = owner.lock();
    if (!controls) {
        return;
    }
    xoj::util::GObjectSPtr<GtkFontDialog> dlg(gtk_font_dialog_new(), xoj::util::adopt);
    gtk_font_dialog_set_title(dlg.get(), _("Select font family"));
    gtk_font_dialog_set_modal(dlg.get(), true);

    struct DialogState {
        std::weak_ptr<Controls> owner;
        ContextKind kind;
        size_t targetKey;
        xoj::fonts::Description stored;  ///< The family which the window was opened for
    };

    GtkRoot* root = gtk_widget_get_root(GTK_WIDGET(revealer));
    xoj::fonts::Description stored(pango_font_description_new());
    if (initialFamily) {
        pango_font_description_set_family(stored.get(), initialFamily->c_str());
    }
    const auto shown = xoj::fonts::shownFont(stored.get());
    PangoFontFamily* initial =
            initialFamily ?
                    pango_font_map_get_family(xoj::fonts::fontMap(), pango_font_description_get_family(shown.get())) :
                    nullptr;
    gtk_font_dialog_choose_family(
            dlg.get(), GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : nullptr, initial, controls->newDialog(),
            +[](GObject* src, GAsyncResult* res, gpointer data) {
                std::unique_ptr<DialogState> st(static_cast<DialogState*>(data));
                xoj::util::GErrorGuard err{};
                PangoFontFamily* chosen =
                        gtk_font_dialog_choose_family_finish(GTK_FONT_DIALOG(src), res, xoj::util::out_ptr(err));
                if (!chosen) {
                    return;
                }
                const char* familyName = pango_font_family_get_name(chosen);
                xoj::fonts::Description answer(pango_font_description_new());
                pango_font_description_set_family(answer.get(), familyName ? familyName : "");
                g_object_unref(chosen);
                const std::string family =
                        pango_font_description_get_family(xoj::fonts::chosenFont(st->stored.get(), answer.get()).get());
                const auto held = st->owner.lock();
                if (family.empty() || !held) {
                    return;
                }
                StyleBar* self = held->bar;
                const StyleBarState now = self->source->state();
                if (now.kind == st->kind && now.targetKey == st->targetKey) {
                    self->apply(StyleEdit{.fontFamily = family});
                }
            },
            new DialogState{owner, last.kind, last.targetKey, std::move(stored)});
}

}  // namespace xoj::stylebar
