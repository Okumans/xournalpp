/*
 * Xournal++
 *
 * The block "label": a text to read
 *
 * @license GNU GPLv2 or later
 */

#include <functional>  // for function
#include <string>      // for string
#include <utility>     // for exchange, move
#include <vector>      // for vector

#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr, GObjectSPtr

#include "BlockReader.h"  // for BlockReader
#include "Colors.h"       // for HUES, inkOn, markOn, isOwnColor
#include "Containers.h"   // for makeNote
#include "Kinds.h"        // for LABEL_BLOCK
#include "Layout.h"       // for STEPS, NARROW, MOST_PADDING_NARROW
#include "PaintedBox.h"   // for newPaintedBox, setPaint

namespace xoj::blocks {
namespace {

constexpr size_t MAX_LETTERS = 10000;
constexpr const char* HOLDER = "xoj-label";

/**
 * The sizes, from small to large. A text which does not fit in its size, or which has more lines than `lines`, takes
 * the next smaller one, down to the first which has no such limit.
 */
struct Size {
    const char* name;
    const char* css;  ///< May be empty
    int lines;        ///< 0: no limit
};
constexpr Size SIZES[] = {{"xs", "blocks-xs", 0},  {"sm", "blocks-sm", 0}, {"md", "", 0},
                          {"lg", "blocks-lg", 0},  {"xl", "blocks-xl", 6}, {"2xl", "blocks-2xl", 5},
                          {"3xl", "blocks-3xl", 4}};
constexpr const Size* NORMAL_SIZE = &SIZES[2];

struct LabelStyle {
    const char* name;
    const char* css;
    bool heading;  ///< It is one for screen readers too, and what follows belongs to it
    bool said;     ///< A screen reader says it when it comes
};
constexpr LabelStyle STYLES[] = {{"heading", "heading", true, false},
                                 {"dimmed", "blocks-dimmed", false, false},
                                 {"success", "success", false, false},
                                 {"warning", "warning", false, false},
                                 {"error", "error", false, true}};

struct Font {
    const char* name;
    const char* css;  ///< May be empty
};
constexpr Font FONTS[] = {
        {"sans", ""}, {"serif", "blocks-f-serif"}, {"mono", "blocks-f-mono"}, {"hand", "blocks-f-hand"}};

/// Everything the author can say about how a label looks
struct LabelLook {
    const Size* size = NORMAL_SIZE;
    const LabelStyle* style = nullptr;
    const Font* font = nullptr;
    const Hue* color = nullptr;
    const Hue* background = nullptr;
    std::string own;  ///< A background of the author's own, "#rrggbb"
    const Step* padding = nullptr;
    std::vector<std::string> classes;  ///< Of the text

    bool hasBackground() const { return background || !own.empty(); }
    /// Where nothing is said, a background brings room
    int paddingStep() const { return padding ? static_cast<int>(padding - STEPS) : hasBackground() ? MD : NONE_STEP; }

    bool operator==(const LabelLook&) const = default;
};

/// One option of the look of a label. A further one, such as a color, is a line in this table
struct LabelOption {
    void (*read)(BlockReader& reader, LabelLook& look);
};
const LabelOption OPTIONS[] = {
        {[](BlockReader& reader, LabelLook& look) {
            if (const Size* size = reader.takeName("size", SIZES)) {
                look.size = size;
            }
        }},
        {[](BlockReader& reader, LabelLook& look) {
            if (reader.source.takeBool("bold").value_or(false)) {
                look.classes.push_back("heading");
            }
        }},
        {[](BlockReader& reader, LabelLook& look) {
            if (const LabelStyle* style = reader.takeName("style", STYLES)) {
                look.style = style;
                look.classes.emplace_back(style->css);
            }
        }},
        {[](BlockReader& reader, LabelLook& look) {
            if (const Font* font = reader.takeName("font", FONTS)) {
                look.font = font;
                if (*font->css) {
                    look.classes.emplace_back(font->css);
                }
            }
        }},
        {[](BlockReader& reader, LabelLook& look) {
            if (const Hue* color = reader.takeName("color", HUES)) {
                look.color = color;
                look.classes.emplace_back(std::string("blocks-c-") + color->name);
            }
        }},
        {[](BlockReader& reader, LabelLook& look) {
            if (const auto wish = reader.source.takeString("background")) {
                if (isOwnColor(*wish)) {
                    look.own = *wish;
                } else {
                    look.background = findHue("background", *wish, "\"#rrggbb\"");
                }
            }
        }},
        {[](BlockReader& reader, LabelLook& look) { look.padding = reader.takeName("padding", STEPS); }},
};

/// What cannot be said at once: there is no silent winner. @throw form::FormError
void checkTogether(const LabelLook& look) {
    // A heading is a size and a weight, not a color
    const bool colored = look.style && !look.style->heading;
    if (colored && look.color) {
        BlockReader::fail(std::string("style = \"") + look.style->name + "\" and color = \"" + look.color->name +
                          "\": both set the color of the text, use one");
    }
    if (!look.own.empty() && (colored || look.color)) {
        BlockReader::fail("background = \"" + look.own +
                          "\": the app picks the color of the text on a color of your own");
    }
}

/**
 * Holds one GtkLabel for each size which the text may take, and shows the largest in which it fits. The choice is made
 * in the layout, so nothing comes a frame late.
 */
class LabelWidget final: public BlockWidget {
public:
    explicit LabelWidget(BlockHost& host): host(host), holder(newPaintedBox(), xoj::util::adopt) {
        g_object_set_data(G_OBJECT(holder.get()), HOLDER, this);
        gtk_widget_set_layout_manager(
                holder.get(),
                gtk_custom_layout_new(
                        +[](GtkWidget*) { return GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH; },
                        +[](GtkWidget* w, GtkOrientation orientation, int forSize, int* least, int* natural,
                            int* leastBaseline, int* naturalBaseline) {
                            of(w)->measure(orientation, forSize, least, natural);
                            *leastBaseline = *naturalBaseline = -1;
                        },
                        +[](GtkWidget* w, int width, int height, int) { of(w)->allocate(width, height); }));
    }
    ~LabelWidget() override {
        g_object_set_data(G_OBJECT(holder.get()), HOLDER, nullptr);
        for (GtkWidget* label: labels) {
            gtk_widget_unparent(label);
        }
    }
    GtkWidget* widget() const override { return holder.get(); }
    void update(const Block& now) override;
    void setAlign(Align align) override;
    std::function<bool()> keepKeyboard(GtkWidget* of) override;
    std::string takeNews() override { return std::exchange(unsaid, false) ? text : std::string(); }

private:
    static LabelWidget* of(GtkWidget* holder) {
        return static_cast<LabelWidget*>(g_object_get_data(G_OBJECT(holder), HOLDER));
    }
    void rebuild(const std::vector<const Size*>& sizes, bool heading);
    GtkWidget* newLabel(bool heading);
    /// The place in `labels` of the one for this width
    size_t choose(int width) const;
    void measure(GtkOrientation orientation, int forSize, int* least, int* natural);
    void allocate(int width, int height);
    /// The room inside, at the sides and above and below
    std::pair<int, int> room() const;
    /// The background, and the color of the text where it goes with it
    void showColors(const LabelLook& now);

    BlockHost& host;
    xoj::util::WidgetSPtr holder;
    std::vector<GtkWidget*> labels;  ///< Largest first; the holder is their parent
    std::vector<const Size*> sizes;  ///< Of the labels
    std::string text;
    LabelLook look;
    const char* background = nullptr;  ///< As it is shown
    bool made = false;
    bool unsaid = false;  ///< The text is one which a screen reader says, and it has not yet
    Align align = Align::FILL;
};

class Label final: public Block {
public:
    Label(std::string text, LabelLook look): text(std::move(text)), look(std::move(look)) {}
    std::unique_ptr<BlockWidget> makeWidget(BlockHost& host, const std::string&,
                                            const std::shared_ptr<BlockState>&) const override {
        return std::make_unique<LabelWidget>(host);
    }
    Traits traits() const override {
        Traits traits;
        traits.wantsWidth = true;
        traits.keepsHeight = look.hasBackground();
        if (look.style && look.style->heading) {
            traits.holdsNext = true;
            traits.stepsAbove = 2;
        }
        return traits;
    }

    const std::string text;
    const LabelLook look;
};

GtkWidget* LabelWidget::newLabel(bool heading) {
    // The role can only be said when the widget is made
    GtkWidget* label =
            heading ?
                    GTK_WIDGET(g_object_new(GTK_TYPE_LABEL, "accessible-role", GTK_ACCESSIBLE_ROLE_HEADING, nullptr)) :
                    gtk_label_new(nullptr);
    GtkLabel* l = GTK_LABEL(label);
    gtk_label_set_wrap(l, true);
    gtk_label_set_wrap_mode(l, PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(l, true);
    gtk_widget_add_css_class(label, "blocks-reading");
    // It takes the keyboard only while the user marks text in it, so that Tab goes past it. can-focus follows: asked to
    // move the keyboard on, a selectable GtkLabel says that it has done so also when it may not take it, and what comes
    // after it in the panel would never be reached
    g_signal_connect(label, "notify::focusable", G_CALLBACK(+[](GtkWidget* w, GParamSpec*, gpointer) {
                         gtk_widget_set_can_focus(w, gtk_widget_get_focusable(w));
                     }),
                     nullptr);
    gtk_widget_set_focusable(label, false);
    GtkGesture* press = gtk_gesture_click_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(press), GTK_PHASE_CAPTURE);
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(press), 0);
    g_signal_connect(press, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double, double, gpointer) {
                         GtkWidget* w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
                         gtk_widget_set_focusable(w, true);
                     }),
                     nullptr);
    gtk_widget_add_controller(label, GTK_EVENT_CONTROLLER(press));
    GtkEventController* focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "leave", G_CALLBACK(+[](GtkEventControllerFocus* controller, gpointer) {
                         gtk_widget_set_focusable(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(controller)),
                                                  false);
                     }),
                     nullptr);
    gtk_widget_add_controller(label, focus);
    return label;
}

void LabelWidget::rebuild(const std::vector<const Size*>& newSizes, bool heading) {
    for (GtkWidget* label: labels) {
        gtk_widget_unparent(label);
    }
    labels.clear();
    sizes = newSizes;
    for (const Size* size: sizes) {
        GtkWidget* label = newLabel(heading);
        if (*size->css) {
            gtk_widget_add_css_class(label, size->css);
        }
        gtk_widget_set_parent(label, holder.get());
        labels.push_back(label);
    }
    setAlign(align);
}

void LabelWidget::update(const Block& now) {
    const auto& label = static_cast<const Label&>(now);
    if (made && label.text == text && label.look == look) {
        return;
    }
    std::vector<const Size*> wanted{label.look.size};
    for (const Size* size = label.look.size; size->lines > 0; --size) {
        wanted.push_back(size - 1);
    }
    const bool heading = label.look.style && label.look.style->heading;
    const bool wasHeading = look.style && look.style->heading;
    const bool said = label.look.style && label.look.style->said;
    const bool changed = !made || label.text != text || !(look.style && look.style->said);
    if (!made || wanted != sizes || heading != wasHeading) {
        rebuild(wanted, heading);
    } else {
        for (GtkWidget* l: labels) {
            for (const std::string& css: look.classes) {
                gtk_widget_remove_css_class(l, css.c_str());
            }
        }
    }
    text = label.text;
    showColors(label.look);
    look = label.look;
    made = true;
    for (GtkWidget* l: labels) {
        if (text != gtk_label_get_text(GTK_LABEL(l))) {  // Else what is marked stays so
            gtk_label_set_text(GTK_LABEL(l), text.c_str());
        }
        for (const std::string& css: look.classes) {
            gtk_widget_add_css_class(l, css.c_str());
        }
    }
    unsaid = said && (changed || unsaid);
    gtk_widget_queue_resize(holder.get());
}

std::pair<int, int> LabelWidget::room() const {
    int sides = STEPS[look.paddingStep()].pixels;
    if (host.getPanelWidth() < NARROW) {
        sides = std::min(sides, MOST_PADDING_NARROW);
    }
    return {sides, (2 * sides + 1) / 3};  // Two thirds above and below
}

void LabelWidget::showColors(const LabelLook& now) {
    showBackground(holder.get(), background, now.background ? now.background->name : nullptr);
    for (const char* css: {"blocks-ink-black", "blocks-ink-white", "blocks-mark-light", "blocks-mark-dark"}) {
        gtk_widget_remove_css_class(holder.get(), css);
    }
    std::optional<GdkRGBA> paint;
    if (GdkRGBA color{}; !now.own.empty() && gdk_rgba_parse(&color, now.own.c_str())) {
        paint = color;
        gtk_widget_add_css_class(holder.get(), (std::string("blocks-ink-") + inkOn(color)).c_str());
        gtk_widget_add_css_class(holder.get(), (std::string("blocks-mark-") + markOn(color)).c_str());
    }
    setPaint(holder.get(), paint);
}

std::function<bool()> LabelWidget::keepKeyboard(GtkWidget* of) {
    // GTK forgets what is marked when a label leaves its box, and marks all of one which gets the keyboard
    int from = 0, to = 0;
    if (!GTK_IS_LABEL(of) || !gtk_label_get_selection_bounds(GTK_LABEL(of), &from, &to)) {
        from = to = 0;
    }
    return [of, from, to]() -> bool {
        gtk_widget_set_focusable(of, true);  // Only while it has the keyboard, see newLabel()
        if (!gtk_widget_grab_focus(of)) {
            return false;
        }
        if (GTK_IS_LABEL(of)) {
            gtk_label_select_region(GTK_LABEL(of), from, to);
        }
        return true;
    };
}

void LabelWidget::setAlign(Align now) {
    align = now;
    const float x = align == Align::CENTER ? 0.5F : align == Align::END ? 1.0F : 0.0F;
    for (GtkWidget* label: labels) {
        gtk_label_set_xalign(GTK_LABEL(label), x);
        gtk_label_set_justify(GTK_LABEL(label), align == Align::CENTER ? GTK_JUSTIFY_CENTER :
                                                align == Align::END    ? GTK_JUSTIFY_RIGHT :
                                                                         GTK_JUSTIFY_LEFT);
    }
}

size_t LabelWidget::choose(int width) const {
    for (size_t i = 0; i + 1 < labels.size(); ++i) {
        // Its own layout has the font of the size; a copy says how it would break at this width
        xoj::util::GObjectSPtr<PangoLayout> layout(pango_layout_copy(gtk_label_get_layout(GTK_LABEL(labels[i]))),
                                                   xoj::util::adopt);
        pango_layout_set_width(layout.get(), width * PANGO_SCALE);
        pango_layout_set_wrap(layout.get(), PANGO_WRAP_WORD);
        int needs = 0;
        pango_layout_get_pixel_size(layout.get(), &needs, nullptr);
        // A word which is wider than the panel does not fit either
        if (needs <= width && pango_layout_get_line_count(layout.get()) <= sizes[i]->lines) {
            return i;
        }
    }
    return labels.size() - 1;
}

void LabelWidget::measure(GtkOrientation orientation, int forSize, int* least, int* natural) {
    const auto [sides, above] = room();
    if (orientation == GTK_ORIENTATION_HORIZONTAL) {
        gtk_widget_measure(labels.back(), orientation, -1, least, nullptr, nullptr, nullptr);
        gtk_widget_measure(labels.front(), orientation, -1, nullptr, natural, nullptr, nullptr);
        *natural = std::max(*least, *natural) + 2 * sides;
        *least += 2 * sides;
    } else {
        const int width = forSize < 0 ? -1 : std::max(0, forSize - 2 * sides);
        GtkWidget* label = labels[width < 0 ? 0 : choose(width)];
        gtk_widget_measure(label, orientation, width, least, natural, nullptr, nullptr);
        *least += 2 * above;
        *natural += 2 * above;
    }
}

void LabelWidget::allocate(int outer, int outerHeight) {
    const auto [sides, above] = room();
    const int width = std::max(0, outer - 2 * sides);
    const int height = std::max(0, outerHeight - 2 * above);
    const size_t chosen = choose(width);
    for (size_t i = 0; i < labels.size(); ++i) {
        gtk_widget_set_child_visible(labels[i], i == chosen);
        // What was marked in another size is not seen, and must not be what Ctrl+C takes
        if (i != chosen && gtk_label_get_selection_bounds(GTK_LABEL(labels[i]), nullptr, nullptr)) {
            gtk_label_select_region(GTK_LABEL(labels[i]), 0, 0);
        }
    }
    gtk_widget_measure(labels[chosen], GTK_ORIENTATION_HORIZONTAL, -1, nullptr, nullptr, nullptr, nullptr);
    gtk_widget_measure(labels[chosen], GTK_ORIENTATION_VERTICAL, width, nullptr, nullptr, nullptr, nullptr);
    const GtkAllocation at{sides, above, width, height};
    gtk_widget_size_allocate(labels[chosen], &at, -1);
}

std::shared_ptr<Block> readLabel(BlockReader& reader) {
    const auto text = reader.source.takeText("text", MAX_LETTERS, true);
    reader.require(text.has_value(), "a label needs \"text\"");
    LabelLook look;
    for (const LabelOption& option: OPTIONS) {
        option.read(reader, look);
    }
    checkTogether(look);
    return std::make_shared<Label>(text.value_or(""), std::move(look));
}

}  // namespace

const BlockKind LABEL_BLOCK = {"label", readLabel};

std::shared_ptr<const Block> makeNote(std::string id, std::string text) {
    LabelLook look;
    look.style = &STYLES[1];
    look.classes.push_back(STYLES[1].css);
    auto note = std::make_shared<Label>(std::move(text), std::move(look));
    note->kind = "label";
    note->id = std::move(id);
    return note;
}

}  // namespace xoj::blocks
