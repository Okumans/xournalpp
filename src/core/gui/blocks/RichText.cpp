/*
 * Xournal++
 *
 * The parts of a Markdown text as widgets
 *
 * @license GNU GPLv2 or later
 */

#include "RichText.h"

#include <algorithm>  // for max, min
#include <utility>    // for move

#include "BlockView.h"  // for letServerTimePass

namespace xoj::blocks {
namespace {

using Part = xoj::markdown::Part;

/// Between the parts, in pixels: see section 7 of the design of the blocks
constexpr int PARAGRAPH_GAP = 12, ITEM_GAP = 6, HEADING_ABOVE = 18, HEADING_BELOW = 6;
constexpr int MARK_GAP = 6, LEVEL_INDENT = 16;
/// A line of code which goes on stands so much further in; this is between lines
constexpr int CODE_INDENT = 16, CODE_LINE_GAP = 3;

/// Height of a text view: it knows its own only after it was laid out, which is too late
int codeHeight(GtkWidget* view, int width) {
    GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    GtkTextIter from, to;
    gtk_text_buffer_get_bounds(buffer, &from, &to);
    char* text = gtk_text_buffer_get_text(buffer, &from, &to, false);
    PangoLayout* layout = gtk_widget_create_pango_layout(view, text);
    g_free(text);
    pango_layout_set_width(layout, std::max(1, width) * PANGO_SCALE);
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
    pango_layout_set_indent(layout, -CODE_INDENT * PANGO_SCALE);
    int height = 0;
    pango_layout_get_pixel_size(layout, nullptr, &height);
    height += CODE_LINE_GAP * pango_layout_get_line_count(layout);
    g_object_unref(layout);
    return height;
}

/// A box with a text view in it, which says its height before it is laid out
GtkWidget* newCodeBox(GtkWidget*& view) {
    view = gtk_text_view_new();
    auto* text = GTK_TEXT_VIEW(view);
    gtk_text_view_set_editable(text, false);
    gtk_text_view_set_cursor_visible(text, false);
    gtk_text_view_set_wrap_mode(text, GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_indent(text, -CODE_INDENT);
    gtk_text_view_set_pixels_inside_wrap(text, CODE_LINE_GAP);
    gtk_text_view_set_pixels_below_lines(text, CODE_LINE_GAP);
    // Code is read from the left in every language
    gtk_widget_set_direction(view, GTK_TEXT_DIR_LTR);
    gtk_widget_set_focusable(view, false);
    GtkWidget* holder = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_layout_manager(
            holder, gtk_custom_layout_new(
                            +[](GtkWidget*) { return GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH; },
                            +[](GtkWidget* w, GtkOrientation orientation, int forSize, int* least, int* natural,
                                int* leastBaseline, int* naturalBaseline) {
                                GtkWidget* view = gtk_widget_get_first_child(w);
                                int ignored = 0;
                                gtk_widget_measure(view, orientation, -1, &ignored, nullptr, nullptr, nullptr);
                                *least = 0;
                                *natural = 200;
                                if (orientation == GTK_ORIENTATION_VERTICAL) {
                                    *least = *natural = codeHeight(view, forSize < 0 ? 100 : forSize);
                                }
                                *leastBaseline = *naturalBaseline = -1;
                            },
                            +[](GtkWidget* w, int width, int height, int) {
                                const GtkAllocation at{0, 0, width, height};
                                gtk_widget_size_allocate(gtk_widget_get_first_child(w), &at, -1);
                            }));
    gtk_box_append(GTK_BOX(holder), view);
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(box, "blocks-code");
    gtk_box_append(GTK_BOX(box), holder);
    return box;
}

/// The text of a label or a text view
std::string textOf(GtkWidget* text) {
    if (GTK_IS_LABEL(text)) {
        return gtk_label_get_text(GTK_LABEL(text));
    }
    GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(text));
    GtkTextIter from, to;
    gtk_text_buffer_get_bounds(buffer, &from, &to);
    char* given = gtk_text_buffer_get_text(buffer, &from, &to, false);
    std::string result = given;
    g_free(given);
    return result;
}

/// Gives a label new markup; what the user has marked in it stays marked while what is before it is the same
void setMarkup(GtkLabel* label, const std::string& markup) {
    int from = 0, to = 0;
    const bool marked = gtk_label_get_selection_bounds(label, &from, &to);
    const std::string before = marked ? gtk_label_get_text(label) : "";
    gtk_label_set_markup(label, markup.c_str());
    if (marked) {
        const std::string now = gtk_label_get_text(label);
        const char* end = g_utf8_offset_to_pointer(before.c_str(), std::max(from, to));
        if (now.compare(0, static_cast<size_t>(end - before.c_str()), before, 0,
                        static_cast<size_t>(end - before.c_str())) == 0) {
            letServerTimePass(GTK_WIDGET(label));  // Else X11 drops the mark again
            gtk_label_select_region(label, from, to);
        }
    }
}

bool sameShape(const Part& a, const Part& b) { return a.kind == b.kind && a.mark == b.mark && a.level == b.level; }

}  // namespace

GtkWidget* newReadingLabel(bool heading) {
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
    // move the keyboard on, a selectable GtkLabel says that it has done so also when it may not take it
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

RichText::RichText(): box(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), xoj::util::adopt) {}

RichText::Shown RichText::make(const Part& part) const {
    Shown made{part, nullptr, nullptr};
    if (!part.isMarkup()) {
        made.widget = newCodeBox(made.text);
        return made;
    }
    made.text = newReadingLabel(part.kind == Part::Kind::HEADING);
    gtk_label_set_xalign(GTK_LABEL(made.text), 0);
    made.widget = made.text;
    if (part.kind == Part::Kind::HEADING) {
        gtk_widget_add_css_class(made.text, "heading");
    } else if (part.kind == Part::Kind::ITEM) {
        // The mark in a column of its own, so that all lines of the text start below each other
        made.widget = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, MARK_GAP);
        GtkWidget* mark = gtk_label_new(part.mark.c_str());
        gtk_label_set_xalign(GTK_LABEL(mark), 0);
        gtk_widget_add_css_class(mark, "blocks-reading");
        gtk_widget_add_css_class(mark, "numeric");
        gtk_widget_set_valign(mark, GTK_ALIGN_BASELINE_FILL);
        gtk_widget_set_valign(made.text, GTK_ALIGN_BASELINE_FILL);
        gtk_widget_set_margin_start(made.widget, LEVEL_INDENT * part.level);
        gtk_box_append(GTK_BOX(made.widget), mark);
        gtk_widget_set_hexpand(made.text, true);
        gtk_box_append(GTK_BOX(made.widget), made.text);
    }
    return made;
}

void RichText::fill(Shown& entry) const {
    if (entry.part.isMarkup()) {
        setMarkup(GTK_LABEL(entry.text), entry.part.text);
    } else {
        GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(entry.text));
        const std::string before = textOf(entry.text);
        const std::string& now = entry.part.text;
        // Code which grows: what is marked at its start stays
        if (now.starts_with(before)) {
            GtkTextIter end;
            gtk_text_buffer_get_end_iter(buffer, &end);
            gtk_text_buffer_insert(buffer, &end, now.c_str() + before.size(), -1);
        } else {
            gtk_text_buffer_set_text(buffer, now.c_str(), static_cast<int>(now.size()));
        }
        gtk_widget_queue_resize(gtk_widget_get_parent(entry.text));
    }
}

void RichText::show(std::vector<Part> parts) {
    size_t same = 0;
    while (same < parts.size() && same < shown.size() && sameShape(parts[same], shown[same].part)) {
        ++same;
    }
    // From the first which is of another sort on, the widgets are made anew
    while (shown.size() > same) {
        gtk_box_remove(GTK_BOX(box.get()), shown.back().widget);
        shown.pop_back();
    }
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i < shown.size()) {
            if (shown[i].part != parts[i]) {
                shown[i].part = std::move(parts[i]);
                fill(shown[i]);
            }
            continue;
        }
        shown.push_back(make(parts[i]));
        fill(shown.back());
        for (const std::string& css: classes) {
            gtk_widget_add_css_class(shown.back().text, css.c_str());
        }
        gtk_box_append(GTK_BOX(box.get()), shown.back().widget);
    }
    space();
}

void RichText::space() {
    for (size_t i = 0; i < shown.size(); ++i) {
        const auto kind = shown[i].part.kind;
        const auto above = i ? shown[i - 1].part.kind : kind;
        const int gap = i == 0                       ? 0 :
                        kind == Part::Kind::HEADING  ? HEADING_ABOVE :
                        above == Part::Kind::HEADING ? HEADING_BELOW :
                        kind == Part::Kind::ITEM     ? ITEM_GAP :
                                                       PARAGRAPH_GAP;
        gtk_widget_set_margin_top(shown[i].widget, gap);
    }
}

void RichText::setTextClass(const char* css, bool on) {
    std::erase(classes, css);
    if (on) {
        classes.emplace_back(css);
    }
    for (const Shown& entry: shown) {
        (on ? gtk_widget_add_css_class : gtk_widget_remove_css_class)(entry.text, css);
    }
}

int RichText::longestLine(int most) const {
    int longest = 0;
    for (const Shown& entry: shown) {
        if (!GTK_IS_LABEL(entry.text) || entry.part.kind == Part::Kind::ITEM) {
            return most;  // A box, or a point with its mark: as wide as there is room
        }
        // A copy says how it breaks at this width
        PangoLayout* layout = pango_layout_copy(gtk_label_get_layout(GTK_LABEL(entry.text)));
        pango_layout_set_width(layout, most * PANGO_SCALE);
        PangoRectangle extents;
        pango_layout_get_pixel_extents(layout, nullptr, &extents);
        g_object_unref(layout);
        longest = std::max(longest, extents.width + 1);
    }
    return std::min(longest, most);
}

std::string RichText::plainText() const {
    std::string all;
    for (const Shown& entry: shown) {
        all += all.empty() ? "" : "\n";
        all += textOf(entry.text);
    }
    return all;
}

std::string RichText::markedText() const {
    for (const Shown& entry: shown) {
        if (GTK_IS_LABEL(entry.text)) {
            int from = 0, to = 0;
            if (gtk_label_get_selection_bounds(GTK_LABEL(entry.text), &from, &to)) {
                const char* text = gtk_label_get_text(GTK_LABEL(entry.text));
                const char* start = g_utf8_offset_to_pointer(text, std::min(from, to));
                const char* end = g_utf8_offset_to_pointer(text, std::max(from, to));
                return std::string(start, end);
            }
        } else {
            GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(entry.text));
            GtkTextIter from, to;
            if (gtk_text_buffer_get_selection_bounds(buffer, &from, &to)) {
                char* given = gtk_text_buffer_get_text(buffer, &from, &to, false);
                std::string result = given;
                g_free(given);
                return result;
            }
        }
    }
    return {};
}

}  // namespace xoj::blocks
