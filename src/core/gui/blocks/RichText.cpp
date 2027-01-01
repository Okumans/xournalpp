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

#include "util/i18n.h"  // for _

#include "BlockView.h"  // for letServerTimePass

namespace xoj::blocks {
namespace {

using Part = xoj::markdown::Part;

/// Between the parts, in pixels: see section 7 of the design of the blocks
constexpr int PARAGRAPH_GAP = 12, ITEM_GAP = 6, HEADING_ABOVE = 18, HEADING_BELOW = 6;
constexpr int MARK_GAP = 6, LEVEL_INDENT = 16;
/// A line of code which goes on stands so much further in; this is between lines
constexpr int CODE_INDENT = 16, CODE_LINE_GAP = 3;

/// A label asks for its least width by breaking after every letter, which takes long for long texts: seconds for some
/// thousand letters without a space. So a part of so many bytes, or with a word of so many letters, and in a long
/// message also a part of fewer bytes, is shown in a text view, which does not ask
constexpr size_t LONG_PART = 1500, LONG_WORD = 200, LONG_MESSAGE = 8000, PART_OF_LONG_MESSAGE = 300;
/// Pango takes long for a long word too, a second for 49000 letters: there a line may break after so many of them
constexpr size_t BREAK_EVERY = 60;
/// A space of no width
constexpr const char* BREAK = "\u200b";

/// Writing without spaces breaks anywhere already, or by a dictionary which a break would disturb
bool makesWords(gunichar c) {
    if (g_unichar_isspace(c)) {
        return false;
    }
    switch (g_unichar_get_script(c)) {
        case G_UNICODE_SCRIPT_HAN:
        case G_UNICODE_SCRIPT_HIRAGANA:
        case G_UNICODE_SCRIPT_KATAKANA:
        case G_UNICODE_SCRIPT_HANGUL:
        case G_UNICODE_SCRIPT_THAI:
        case G_UNICODE_SCRIPT_LAO:
        case G_UNICODE_SCRIPT_KHMER:
        case G_UNICODE_SCRIPT_MYANMAR:
            return false;
        default:
            return true;
    }
}

/**
 * Goes through the letters of a text or of Pango markup: an entity is one letter, a tag none.
 * @param letter the bytes of one letter, and how many letters its word had before it
 */
template <class Fun>
void forLetters(const std::string& text, bool markup, Fun letter) {
    size_t word = 0;
    for (size_t at = 0; at < text.size();) {
        size_t end = at + 1;
        gunichar c = static_cast<unsigned char>(text[at]);
        if (markup && (c == '<' || c == '&')) {
            end = std::min(text.find(c == '<' ? '>' : ';', at), text.size() - 1) + 1;
            if (c == '<') {
                letter(at, end, size_t{0}, false);
                at = end;
                continue;
            }
        } else if (c >= 0x80) {
            c = g_utf8_get_char(text.c_str() + at);
            end = at + static_cast<size_t>(g_utf8_next_char(text.c_str() + at) - (text.c_str() + at));
        }
        const bool mark = c >= 0x80 && g_unichar_ismark(c);
        if (!mark) {
            word = makesWords(c) ? word + 1 : 0;
        }
        letter(at, end, word, !mark);
        at = end;
    }
}

size_t longestWord(const std::string& text, bool markup) {
    size_t longest = 0;
    forLetters(text, markup, [&](size_t, size_t, size_t word, bool) { longest = std::max(longest, word); });
    return longest;
}

/// The text with places to break its long words. What a longer text begins with is broken alike
std::string breakable(const std::string& text, bool markup) {
    std::string out;
    out.reserve(text.size());
    forLetters(text, markup, [&](size_t at, size_t end, size_t word, bool starts) {
        if (starts && word > BREAK_EVERY && word % BREAK_EVERY == 1) {
            out += BREAK;
        }
        out.append(text, at, end - at);
    });
    return out;
}

/// Without the places to break
std::string unbroken(std::string text) {
    for (size_t at = text.find(BREAK); at != std::string::npos; at = text.find(BREAK, at)) {
        text.erase(at, std::char_traits<char>::length(BREAK));
    }
    return text;
}

/// The offset in letters in the broken form of a text, of one in its plain form
int brokenOffset(const std::string& broken, int offset) {
    int plain = 0, at = 0;
    for (const char* c = broken.c_str(); *c && plain < offset; c = g_utf8_next_char(c), ++at) {
        plain += g_utf8_get_char(c) != 0x200B;
    }
    return at;
}

/// The marked text of a label or a text view, as offsets in letters. @return whether there is one
bool markOf(GtkWidget* text, int& from, int& to) {
    if (GTK_IS_LABEL(text)) {
        if (!gtk_label_get_selection_bounds(GTK_LABEL(text), &from, &to)) {
            return false;
        }
        if (from > to) {
            std::swap(from, to);
        }
        return true;
    }
    GtkTextIter a, b;
    if (!gtk_text_buffer_get_selection_bounds(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), &a, &b)) {
        return false;
    }
    from = gtk_text_iter_get_offset(&a);
    to = gtk_text_iter_get_offset(&b);
    return true;
}

void mark(GtkWidget* text, int from, int to) {
    letServerTimePass(text);  // Else X11 drops the mark again
    if (GTK_IS_LABEL(text)) {
        gtk_label_select_region(GTK_LABEL(text), from, to);
        return;
    }
    GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(text));
    GtkTextIter a, b;
    gtk_text_buffer_get_iter_at_offset(buffer, &a, from);
    gtk_text_buffer_get_iter_at_offset(buffer, &b, to);
    gtk_text_buffer_select_range(buffer, &a, &b);
}

/**
 * A text takes the keyboard only while the user marks in it, so that Tab goes past it, and Ctrl+C copies what is
 * marked. can-focus follows: asked to move the keyboard on, a selectable GtkLabel says that it has done so also when it
 * may not take it, and what comes after it in the panel would never be reached
 */
void focusWhilePressed(GtkWidget* widget) {
    g_signal_connect(widget, "notify::focusable", G_CALLBACK(+[](GtkWidget* w, GParamSpec*, gpointer) {
                         gtk_widget_set_can_focus(w, gtk_widget_get_focusable(w));
                     }),
                     nullptr);
    gtk_widget_set_focusable(widget, false);
    GtkGesture* press = gtk_gesture_click_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(press), GTK_PHASE_CAPTURE);
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(press), 0);
    g_signal_connect(press, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double, double, gpointer) {
                         GtkWidget* w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
                         gtk_widget_set_focusable(w, true);
                     }),
                     nullptr);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(press));
    GtkEventController* focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "leave", G_CALLBACK(+[](GtkEventControllerFocus* controller, gpointer) {
                         gtk_widget_set_focusable(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(controller)),
                                                  false);
                     }),
                     nullptr);
    gtk_widget_add_controller(widget, focus);
}

/// Height of a text view: it knows its own only after it was laid out, which is too late
int textHeight(GtkWidget* view, int width) {
    const auto* markup = static_cast<const std::string*>(g_object_get_data(G_OBJECT(view), "xoj-markup"));
    PangoLayout* layout = gtk_widget_create_pango_layout(view, nullptr);
    if (markup) {
        pango_layout_set_markup(layout, markup->c_str(), -1);
    } else {
        GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
        GtkTextIter from, to;
        gtk_text_buffer_get_bounds(buffer, &from, &to);
        char* text = gtk_text_buffer_get_text(buffer, &from, &to, false);
        pango_layout_set_text(layout, text, -1);
        g_free(text);
    }
    pango_layout_set_width(layout, std::max(1, width) * PANGO_SCALE);
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
    pango_layout_set_indent(layout, gtk_text_view_get_indent(GTK_TEXT_VIEW(view)) * PANGO_SCALE);
    int height = 0;
    pango_layout_get_pixel_size(layout, nullptr, &height);
    height += CODE_LINE_GAP * pango_layout_get_line_count(layout);
    g_object_unref(layout);
    return height;
}

/// A text view in a box which says its height before it is laid out
GtkWidget* newTextHolder(GtkWidget*& view, bool code) {
    view = gtk_text_view_new();
    auto* text = GTK_TEXT_VIEW(view);
    gtk_text_view_set_editable(text, false);
    gtk_text_view_set_cursor_visible(text, false);
    gtk_text_view_set_accepts_tab(text, false);
    gtk_text_view_set_wrap_mode(text, GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_indent(text, code ? -CODE_INDENT : 0);
    gtk_text_view_set_pixels_inside_wrap(text, CODE_LINE_GAP);
    gtk_text_view_set_pixels_below_lines(text, CODE_LINE_GAP);
    if (code) {
        // Code is read from the left in every language
        gtk_widget_set_direction(view, GTK_TEXT_DIR_LTR);
    }
    focusWhilePressed(view);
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
                                    *least = *natural = textHeight(view, forSize < 0 ? 100 : forSize);
                                }
                                *leastBaseline = *naturalBaseline = -1;
                            },
                            +[](GtkWidget* w, int width, int height, int) {
                                const GtkAllocation at{0, 0, width, height};
                                gtk_widget_size_allocate(gtk_widget_get_first_child(w), &at, -1);
                            }));
    gtk_box_append(GTK_BOX(holder), view);
    return holder;
}

/// The box of a code block, with a button which copies all of it
GtkWidget* newCodeBox(GtkWidget*& view) {
    GtkWidget* holder = newTextHolder(view, true);
    GtkWidget* copy = gtk_button_new_from_icon_name("edit-copy-symbolic");
    gtk_widget_add_css_class(copy, "flat");
    gtk_widget_add_css_class(copy, "blocks-copy");
    gtk_widget_set_halign(copy, GTK_ALIGN_END);
    gtk_widget_set_tooltip_text(copy, _("Copy code"));
    gtk_accessible_update_property(GTK_ACCESSIBLE(copy), GTK_ACCESSIBLE_PROPERTY_LABEL, _("Copy code"), -1);
    g_signal_connect(copy, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer view) {
                         GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
                         GtkTextIter from;
                         GtkTextIter to;
                         gtk_text_buffer_get_bounds(buffer, &from, &to);
                         char* text = gtk_text_buffer_get_text(buffer, &from, &to, false);
                         gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(button)), unbroken(text).c_str());
                         g_free(text);
                     }),
                     view);
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(box, "blocks-code");
    gtk_box_append(GTK_BOX(box), copy);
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
    const bool marked = markOf(GTK_WIDGET(label), from, to);
    const std::string before = marked ? gtk_label_get_text(label) : "";
    gtk_label_set_markup(label, markup.c_str());
    if (marked) {
        const std::string now = gtk_label_get_text(label);
        const auto length = static_cast<size_t>(g_utf8_offset_to_pointer(before.c_str(), to) - before.c_str());
        if (now.compare(0, length, before, 0, length) == 0) {
            mark(GTK_WIDGET(label), from, to);
        }
    }
}

/// The same for a text view. Code which grows gets the new end only; either way the mark does not grow with it
void setBuffer(GtkWidget* view, const std::string& shown, bool markup) {
    GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    int from = 0, to = 0;
    const bool marked = markOf(view, from, to);
    const std::string before = textOf(view);
    if (!markup && shown.starts_with(before)) {
        GtkTextIter end;
        gtk_text_buffer_get_end_iter(buffer, &end);
        gtk_text_buffer_insert(buffer, &end, shown.c_str() + before.size(), -1);
    } else {
        gtk_text_buffer_set_text(buffer, "", 0);
        GtkTextIter start;
        gtk_text_buffer_get_start_iter(buffer, &start);
        if (markup) {
            gtk_text_buffer_insert_markup(buffer, &start, shown.c_str(), -1);
        } else {
            gtk_text_buffer_insert(buffer, &start, shown.c_str(), -1);
        }
    }
    g_object_set_data_full(
            G_OBJECT(view), "xoj-markup", markup ? new std::string(shown) : nullptr,
            +[](gpointer d) { delete static_cast<std::string*>(d); });
    if (marked) {
        const std::string now = textOf(view);
        const auto length = static_cast<size_t>(g_utf8_offset_to_pointer(before.c_str(), to) - before.c_str());
        int nowFrom = 0, nowTo = 0;
        if (now.compare(0, length, before, 0, length) == 0 &&
            (!markOf(view, nowFrom, nowTo) || nowFrom != from || nowTo != to)) {
            mark(view, from, to);
        }
    }
    gtk_widget_queue_resize(gtk_widget_get_parent(view));
}

/// Whether a part is shown in a text view
bool wantsView(const Part& part, size_t messageBytes) {
    return !part.isMarkup() || part.text.size() > LONG_PART ||
           (messageBytes > LONG_MESSAGE && part.text.size() > PART_OF_LONG_MESSAGE) ||
           longestWord(part.text, true) > LONG_WORD;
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
    focusWhilePressed(label);
    return label;
}

RichText::RichText(): box(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), xoj::util::adopt) {}

RichText::Shown RichText::make(const Part& part, bool view) const {
    Shown made{part, nullptr, nullptr};
    if (!part.isMarkup()) {
        made.widget = newCodeBox(made.text);
        return made;
    }
    if (view) {
        made.widget = newTextHolder(made.text, false);
        gtk_widget_add_css_class(made.text, "blocks-prose");
    } else {
        made.text = newReadingLabel(part.kind == Part::Kind::HEADING);
        gtk_label_set_xalign(GTK_LABEL(made.text), 0);
        made.widget = made.text;
    }
    if (part.kind == Part::Kind::HEADING) {
        gtk_widget_add_css_class(made.text, "heading");
    } else if (part.kind == Part::Kind::ITEM) {
        // The mark in a column of its own, so that all lines of the text start below each other
        GtkWidget* content = made.widget;
        made.widget = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, MARK_GAP);
        GtkWidget* bullet = gtk_label_new(part.mark.c_str());
        gtk_label_set_xalign(GTK_LABEL(bullet), 0);
        gtk_widget_add_css_class(bullet, "blocks-reading");
        gtk_widget_add_css_class(bullet, "numeric");
        gtk_widget_set_valign(bullet, view ? GTK_ALIGN_START : GTK_ALIGN_BASELINE_FILL);
        gtk_widget_set_valign(content, view ? GTK_ALIGN_START : GTK_ALIGN_BASELINE_FILL);
        gtk_widget_set_margin_start(made.widget, LEVEL_INDENT * part.level);
        gtk_box_append(GTK_BOX(made.widget), bullet);
        gtk_widget_set_hexpand(content, true);
        gtk_box_append(GTK_BOX(made.widget), content);
    }
    return made;
}

void RichText::fill(Shown& entry) const {
    if (GTK_IS_LABEL(entry.text)) {
        setMarkup(GTK_LABEL(entry.text), entry.part.text);
    } else {
        const bool markup = entry.part.isMarkup();
        setBuffer(entry.text, breakable(entry.part.text, markup), markup);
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
    size_t bytes = 0;
    for (const Part& part: parts) {
        bytes += part.text.size();
    }
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i < shown.size() && shown[i].part == parts[i]) {
            continue;
        }
        // What is in a text view stays in one
        const bool view = wantsView(parts[i], bytes) || (i < shown.size() && GTK_IS_TEXT_VIEW(shown[i].text));
        int from = 0, to = 0;
        bool marked = false;
        std::string before;
        if (i < shown.size() && view && GTK_IS_LABEL(shown[i].text)) {
            // It has grown long: another widget takes its place, with the same text marked
            marked = markOf(shown[i].text, from, to);
            before = textOf(shown[i].text);
            gtk_box_remove(GTK_BOX(box.get()), shown[i].widget);
            shown[i] = make(parts[i], true);
            gtk_box_insert_child_after(GTK_BOX(box.get()), shown[i].widget, i ? shown[i - 1].widget : nullptr);
            dress(shown[i]);
        } else if (i == shown.size()) {
            shown.push_back(make(parts[i], view));
            dress(shown.back());
            gtk_box_append(GTK_BOX(box.get()), shown.back().widget);
        }
        shown[i].part = std::move(parts[i]);
        fill(shown[i]);
        if (marked && textOf(shown[i].text).size() >= before.size()) {
            const std::string broken = breakable(textOf(shown[i].text), false);
            mark(shown[i].text, brokenOffset(broken, from), brokenOffset(broken, to));
        }
    }
    space();
}

void RichText::dress(const Shown& entry) const {
    for (const std::string& css: classes) {
        gtk_widget_add_css_class(entry.text, css.c_str());
    }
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

std::string RichText::markedText() const {
    for (const Shown& entry: shown) {
        int from = 0, to = 0;
        if (markOf(entry.text, from, to)) {
            const std::string text = textOf(entry.text);
            const char* start = g_utf8_offset_to_pointer(text.c_str(), from);
            const char* end = g_utf8_offset_to_pointer(text.c_str(), to);
            const std::string marked(start, end);
            return GTK_IS_TEXT_VIEW(entry.text) ? unbroken(marked) : marked;
        }
    }
    return {};
}

}  // namespace xoj::blocks
