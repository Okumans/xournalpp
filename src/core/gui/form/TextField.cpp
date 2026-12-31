#include <cmath>      // for round

#include <adwaita.h>

#include "util/GtkUtil.h"  // for setAccessibleNameAndValue
#include "util/i18n.h"     // for _
#include "util/raii/CStringWrapper.h"  // for OwnedCString

#include "BarControl.h"
#include "Field.h"
#include "FieldRow.h"

namespace xoj::form {
namespace {

bool isControl(unsigned char c) { return c < 0x20 || c == 0x7f; }

/**
 * A text as a field keeps it: lines end with "\n" only, and what else is no letter is a space. In a text of one line
 * the end of a line is a space too, and a tab. So each text which was typed or pasted can be set again
 */
std::string clean(const std::string& text, bool oneLine) {
    std::string result;
    result.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (c == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                ++i;
            }
            c = '\n';
        }
        const bool stays = !oneLine && (c == '\n' || c == '\t');
        result += isControl(static_cast<unsigned char>(c)) && !stays ? ' ' : c;
    }
    return result;
}
std::string onOneLine(const std::string& text) { return clean(text, true); }

/// The most letters of a text
constexpr int MOST_LETTERS = 65000;
/// A GtkEntry, which shows a text of one line, holds no more bytes than this
constexpr size_t MOST_BYTES_OF_A_LINE = 65534;

bool isTooLong(const std::string& text, bool oneLine) {
    return g_utf8_strlen(text.c_str(), static_cast<gssize>(text.size())) > MOST_LETTERS ||
           (oneLine && text.size() > MOST_BYTES_OF_A_LINE);
}

/// Into an entry, which limits what is typed and pasted, but what is shown must not be cut by that
void showInEntry(GtkWidget* entry, const std::string& text) {
    auto* editable = GTK_EDITABLE(entry);
    auto* inner = GTK_TEXT(gtk_editable_get_delegate(editable));
    // Setting the same text would move the cursor
    if (text != gtk_editable_get_text(editable)) {
        gtk_text_set_max_length(inner, 0);  // It may have been stored by hand
        gtk_editable_set_text(editable, text.c_str());
    }
    const bool fits = !isTooLong(text, true);
    if (fits) {
        gtk_text_set_max_length(inner, MOST_LETTERS);
    }
    // One which the entry cannot hold is cut here: it cannot be changed, so it is not stored like this
    gtk_editable_set_editable(editable, fits);
}

class TextRow final: public FieldRow {
public:
    explicit TextRow(const Field& field): FieldRow(adw_entry_row_new()) {
        describe(field);
        changesWith(getWidget(), "changed");
        useTextOf(getWidget());
    }

private:
    void display(const json::Value& value) override { showInEntry(getWidget(), std::get<std::string>(value.data)); }
    json::Value read() const override { return {onOneLine(gtk_editable_get_text(GTK_EDITABLE(getWidget())))}; }
};

/// A line of text in a frame
class TextCompact final: public FieldRow {
public:
    TextCompact(): FieldRow(gtk_entry_new()) {
        gtk_editable_set_width_chars(GTK_EDITABLE(getWidget()), 1);
        changesWith(getWidget(), "changed");
        useTextOf(getWidget());
    }
    std::function<bool()> keepKeyboard(GtkWidget* of) override { return keepCursor(of); }

private:
    void display(const json::Value& value) override { showInEntry(getWidget(), std::get<std::string>(value.data)); }
    json::Value read() const override { return {onOneLine(gtk_editable_get_text(GTK_EDITABLE(getWidget())))}; }
};

/**
 * A text of up to `lines` lines, which grows with what is typed and scrolls then. Enter is "done" if the panel says
 * so, else a new line, and Shift+Enter is a new line in any case
 */
class LinesCompact final: public FieldRow {
public:
    explicit LinesCompact(int lines):
            FieldRow(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0)), lines(lines), view(gtk_text_view_new()) {
        constexpr int BETWEEN_LINES = 3;
        gtk_text_view_set_wrap_mode(textView(), GTK_WRAP_WORD_CHAR);
        gtk_text_view_set_pixels_inside_wrap(textView(), BETWEEN_LINES);
        gtk_text_view_set_pixels_below_lines(textView(), BETWEEN_LINES);
        gtk_text_view_set_accepts_tab(textView(), false);
        GtkWidget* scrolled = gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scrolled), true);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), view);
        gtk_box_append(GTK_BOX(getWidget()), scrolled);
        gtk_widget_add_css_class(getWidget(), "blocks-lines");
        setControl(view, "");

        GtkTextBuffer* buffer = gtk_text_view_get_buffer(textView());
        changesWith(buffer, "changed");
        watch(buffer);
        g_signal_connect(buffer, "insert-text", G_CALLBACK(&LinesCompact::limit), this);
        watchComposing(view);
        // The height of a line is known with the font
        watch(view);
        g_signal_connect_swapped(view, "map", G_CALLBACK(+[](LinesCompact* self) { self->limitHeight(); }), this);
        // GTK keeps the old height of the page after the text has grown, and scrolls it up by a line
        GtkAdjustment* place = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scrolled));
        watch(place);
        g_signal_connect(place, "changed", G_CALLBACK(+[](GtkAdjustment* place, gpointer self) {
                             const double most = gtk_adjustment_get_upper(place) - gtk_adjustment_get_page_size(place);
                             if (most > 0) {
                                 gtk_widget_queue_allocate(static_cast<LinesCompact*>(self)->view);
                             }
                         }),
                         this);

        GtkEventController* keys = gtk_event_controller_key_new();
        // Before the view makes a new line of it
        gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
        watch(keys);
        g_signal_connect(keys, "key-pressed", G_CALLBACK(&LinesCompact::keyPressed), this);
        gtk_widget_add_controller(view, keys);
    }

    std::function<bool()> keepKeyboard(GtkWidget* of) override {
        // The buffer keeps the cursor and the marked text, and taking the keyboard changes neither
        return [of]() -> bool { return gtk_widget_grab_focus(of); };
    }

private:
    GtkTextView* textView() const { return GTK_TEXT_VIEW(view); }
    void limitHeight() {
        PangoLayout* one = gtk_widget_create_pango_layout(view, "Ay");
        int height = 0;
        pango_layout_get_pixel_size(one, nullptr, &height);
        g_object_unref(one);
        const int high = lines * height + (lines - 1) * gtk_text_view_get_pixels_inside_wrap(textView()) +
                         gtk_text_view_get_pixels_below_lines(textView());
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(gtk_widget_get_parent(view)), high);
    }
    /// Of what is typed or pasted, as much as fits
    static void limit(GtkTextBuffer* buffer, GtkTextIter* at, const char* text, int bytes, LinesCompact* self) {
        const glong room = MOST_LETTERS - gtk_text_buffer_get_char_count(buffer);
        if (self->isShowing() || g_utf8_strlen(text, bytes) <= room) {
            return;
        }
        g_signal_stop_emission_by_name(buffer, "insert-text");
        if (room > 0) {
            const std::string part(text, static_cast<const char*>(g_utf8_offset_to_pointer(text, room)));
            g_signal_handlers_block_by_func(buffer, reinterpret_cast<gpointer>(&LinesCompact::limit), self);
            gtk_text_buffer_insert(buffer, at, part.c_str(), static_cast<int>(part.size()));
            g_signal_handlers_unblock_by_func(buffer, reinterpret_cast<gpointer>(&LinesCompact::limit), self);
        }
    }
    static gboolean keyPressed(GtkEventControllerKey* keys, guint key, guint, GdkModifierType mods,
                               LinesCompact* self) {
        const bool enter = key == GDK_KEY_Return || key == GDK_KEY_KP_Enter || key == GDK_KEY_ISO_Enter;
        const Listener& listener = self->getListener();
        if (!enter || (mods & (GDK_SHIFT_MASK | GDK_CONTROL_MASK | GDK_ALT_MASK)) || !listener.takesEnter ||
            !listener.takesEnter()) {
            return false;
        }
        // Enter may belong to an input method, which has its turn first
        GdkEvent* event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(keys));
        if (!gtk_text_view_im_context_filter_keypress(self->textView(), event) && listener.activated) {
            listener.activated();
        }
        return true;
    }

    void display(const json::Value& value) override {
        const auto& text = std::get<std::string>(value.data);
        if (text != textOfView()) {
            gtk_text_buffer_set_text(gtk_text_view_get_buffer(textView()), text.c_str(), -1);
        }
    }
    std::string textOfView() const {
        GtkTextBuffer* buffer = gtk_text_view_get_buffer(textView());
        GtkTextIter from;
        GtkTextIter to;
        gtk_text_buffer_get_bounds(buffer, &from, &to);
        const auto text = xoj::util::OwnedCString::assumeOwnership(gtk_text_buffer_get_text(buffer, &from, &to, true));
        return text.get();
    }
    json::Value read() const override { return {clean(textOfView(), false)}; }

    int lines;
    GtkWidget* view;
};

class TextInBar final: public BarControl {
public:
    TextInBar(BarHost& host, const Field& field):
            BarControl(host), field(field), entry(host, field, [](const std::string& text) {
                return BarEntry::Reading{json::Value{onOneLine(text)}, {}};
            }) {
        GtkWidget* content = newMenuContent(field);
        gtk_box_append(GTK_BOX(content), entry.getWidget());
        const auto menu = host.newMenu(content);
        widget = menu.button;
        entry.closeWith(menu.popover);
        label = newCutLabel();
        gtk_menu_button_set_child(GTK_MENU_BUTTON(widget), label);
        gtk_widget_set_tooltip_text(widget, tooltipOf(field).c_str());
    }
    void show(const json::Value& value) override {
        const auto& text = std::get<std::string>(value.data);
        const std::string seen = text.find_first_not_of(' ') == std::string::npos ? _("Empty") : text;
        gtk_label_set_text(GTK_LABEL(label), seen.c_str());
        xoj::util::gtk::setAccessibleNameAndValue(widget, field.getLabel(), seen);
        entry.show(text);
    }

private:
    const Field& field;
    BarEntry entry;
    GtkWidget* label;
};

class TextField final: public Field {
public:
    TextField(bool required, int lines): required(required), lines(lines) {}

    std::optional<json::Value> accept(const json::Value& value) const override {
        const auto* text = std::get_if<std::string>(&value.data);
        if (!text) {
            return std::nullopt;
        }
        std::string cleaned = clean(*text, lines <= 1);
        return isTooLong(cleaned, lines <= 1) ? std::nullopt : std::optional(json::Value{std::move(cleaned)});
    }
    std::optional<json::Value> repair(const json::Value& value) const override {
        const auto* text = std::get_if<std::string>(&value.data);
        return text ? std::optional(json::Value{clean(*text, lines <= 1)}) : std::nullopt;
    }
    std::string describeValues() const override {
        const std::string letters = " of at most " + std::to_string(MOST_LETTERS) + " letters";
        return lines > 1 ? "a text" + letters :
                           "a text of one line" + letters + " and " + std::to_string(MOST_BYTES_OF_A_LINE) + " bytes";
    }
    bool hasEnter() const override { return true; }
    unsigned changeDelayMs() const override { return 300; }
    std::string refusal(const json::Value& value) const override {
        const bool empty = std::get<std::string>(value.data).find_first_not_of(' ') == std::string::npos;
        return required && empty ? _("Enter something here") : "";
    }
    std::unique_ptr<FieldRow> makeRow() const override { return std::make_unique<TextRow>(*this); }
    std::unique_ptr<FieldRow> makeCompact() const override {
        if (lines > 1) {
            return std::make_unique<LinesCompact>(lines);
        }
        return std::make_unique<TextCompact>();
    }
    std::unique_ptr<BarControl> makeBarControl(BarHost& host) const override {
        return std::make_unique<TextInBar>(host, *this);
    }

private:
    bool required;
    int lines;
};

}  // namespace

const FieldKind TEXT_FIELD = {"text",
                              [](FieldOptions& options) -> std::unique_ptr<Field> {
                                  const bool required = options.takeBool("required", false);
                                  const auto lines = options.takeNumber("lines");
                                  if (lines && !(*lines >= 2 && *lines <= 10 && std::round(*lines) == *lines)) {
                                      throw FormError("\"lines\" must be a whole number from 2 to 10");
                                  }
                                  return std::make_unique<TextField>(required, lines ? static_cast<int>(*lines) : 1);
                              },
                              [](const Field&) { return json::Value{std::string()}; }};

}  // namespace xoj::form
