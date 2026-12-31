/*
 * Xournal++
 *
 * The block "messages": the view of a chat. A message of the user stands in a bubble at the end, the others are text
 * over the whole width. Of 500 messages only the last ones are made at once, the others while there is nothing else to
 * do; only those near what is seen have a place in the layout.
 *
 * @license GNU GPLv2 or later
 */

#include "MessagesBlock.h"

#include <algorithm>      // for max, min
#include <memory>         // for unique_ptr, make_shared
#include <string>         // for string
#include <unordered_map>  // for unordered_map
#include <unordered_set>  // for unordered_set
#include <utility>        // for move
#include <vector>         // for vector

#include <gtk/gtk.h>

#include "gui/form/Field.h"         // for FormError
#include "util/Markdown.h"          // for read, plain
#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr
#include "util/raii/GSourceURef.h"  // for GSourceURef
#include "util/i18n.h"              // for _

#include "BlockReader.h"   // for BlockReader
#include "Kinds.h"         // for MESSAGES_BLOCK
#include "Layout.h"        // for NARROW
#include "RichText.h"      // for RichText
#include "ScrollColumn.h"  // for newScrollColumn

namespace xoj::blocks {
namespace {

constexpr size_t MAX_MESSAGES = 500;
constexpr size_t MAX_LETTERS = 50000;
constexpr size_t MAX_ALL_LETTERS = 1000000;
constexpr size_t MAX_NAME = 200;
constexpr size_t MAX_EMPTY = 1000;
/// Of a new message a screen reader says so much
constexpr glong MAX_SAID = 1000;
/// Between messages: a question to its answer and one answer to the next; before the next question; two of the user
constexpr int ANSWER_GAP = 18, EXCHANGE_GAP = 32, SAME_GAP = 6;
/// Inside of a bubble above and below, and at the sides; free at its start. The first of each pair for a narrow panel
constexpr int BUBBLE_Y[] = {8, 9}, BUBBLE_X[] = {12, 14}, BUBBLE_FREE[] = {12, 24};
constexpr int WORKING_GAP = 12, SPINNER_GAP = 8;
/// What is made at once, before the first frame: the newest messages, up to so many letters and so many messages
constexpr size_t FIRST_LETTERS = 2000, FIRST_MESSAGES = 30, FIRST_LEAST = 6;
/// A step of the work which is left, in microseconds. The frame after it needs time too
constexpr gint64 STEP = 3000;

size_t bubbleMeasures = 0;
double longestStep = 0;  ///< Of the work in idle time, in milliseconds

struct Item {
    std::string id;
    std::string text;
    std::string name;
    bool own = false;
    bool busy = false;
    bool error = false;
    bool markdown = false;
    bool operator==(const Item&) const = default;
};

struct Spec {
    std::string name;
    std::string empty;
    std::vector<Item> items;
    bool older = false;  ///< Not all are shown
};

// ------------------------------------------------------------------------------------------------- one message

/// A widget with a layout of its own: the bubble, the text in it, and the sign that more comes
class Message {
public:
    Message(const Item& item, const BlockHost& host): host(host), root(newRoot(), xoj::util::adopt) {
        GtkWidget* widget = root.get();
        g_object_set_data(G_OBJECT(widget), "xoj-message", this);
        gtk_widget_add_css_class(widget, "blocks-message");
        if (item.own) {
            bubble = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
            gtk_widget_add_css_class(bubble, "blocks-bubble");
            gtk_box_append(GTK_BOX(widget), bubble);
        }
        gtk_box_append(GTK_BOX(widget), rich.widget());
        gtk_widget_set_layout_manager(
                widget,
                gtk_custom_layout_new(
                        +[](GtkWidget*) { return GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH; },
                        +[](GtkWidget* w, GtkOrientation orientation, int forSize, int* least, int* natural,
                            int* leastBaseline, int* naturalBaseline) {
                            of(w)->measure(orientation, forSize, least, natural);
                            *leastBaseline = *naturalBaseline = -1;
                        },
                        +[](GtkWidget* w, int width, int height, int) { of(w)->allocate(width, height); }));
        apply(item);
    }
    ~Message() { g_object_set_data(G_OBJECT(root.get()), "xoj-message", nullptr); }
    Message(const Message&) = delete;
    Message& operator=(const Message&) = delete;

    /// A group, so that a screen reader reads who wrote it
    static GtkWidget* newRoot() {
        return GTK_WIDGET(g_object_new(GTK_TYPE_BOX, "orientation", GTK_ORIENTATION_VERTICAL, "accessible-role",
                                       GTK_ACCESSIBLE_ROLE_GROUP, nullptr));
    }

    static Message* of(GtkWidget* widget) {
        return static_cast<Message*>(g_object_get_data(G_OBJECT(widget), "xoj-message"));
    }
    GtkWidget* widget() const { return root.get(); }
    const Item& item() const { return shown; }
    const RichText& text() const { return rich; }

    void apply(const Item& item) {
        std::vector<xoj::markdown::Part> parts;
        if (item.markdown) {
            parts = xoj::markdown::read(item.text, item.busy);
        } else if (!item.text.empty()) {
            parts.push_back(xoj::markdown::plain(item.text));
        }
        rich.show(std::move(parts));
        rich.setTextClass("error", item.error);
        if (item.busy && !working) {
            working = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, SPINNER_GAP);
            GtkWidget* spinner = gtk_spinner_new();
            gtk_spinner_start(GTK_SPINNER(spinner));
            gtk_box_append(GTK_BOX(working), spinner);
            GtkWidget* word = gtk_label_new(_("Working\u2026"));
            gtk_widget_add_css_class(word, "blocks-sm");
            gtk_widget_add_css_class(word, "blocks-dimmed");
            gtk_box_append(GTK_BOX(working), word);
            gtk_box_append(GTK_BOX(root.get()), working);
        } else if (!item.busy && working) {
            gtk_box_remove(GTK_BOX(root.get()), std::exchange(working, nullptr));
        }
        if (!item.own && !item.name.empty()) {
            gtk_accessible_update_property(GTK_ACCESSIBLE(root.get()), GTK_ACCESSIBLE_PROPERTY_LABEL, item.name.c_str(),
                                           -1);
        } else {
            gtk_accessible_reset_property(GTK_ACCESSIBLE(root.get()), GTK_ACCESSIBLE_PROPERTY_LABEL);
        }
        shown = item;
        measuredFor = -1;
        gtk_widget_queue_resize(root.get());
    }

private:
    int narrow() const { return host.getPanelWidth() < NARROW ? 0 : 1; }
    /// The width of the text, and where it starts, in a row of this width
    std::pair<int, int> place(int width) {
        if (!bubble) {
            return {0, width};
        }
        const int at = narrow();
        const int room = std::max(0, width - BUBBLE_FREE[at] - 2 * BUBBLE_X[at]);
        // As wide as the longest line. Measured once for each text and room
        if (measuredFor != room) {
            measuredFor = room;
            // A label may want a pixel or two more than its letters
            int least = 0;
            gtk_widget_measure(rich.widget(), GTK_ORIENTATION_HORIZONTAL, -1, &least, nullptr, nullptr, nullptr);
            longest = std::max(least, rich.longestLine(room));
            ++bubbleMeasures;
        }
        return {width - longest - BUBBLE_X[at], longest};
    }

    void measure(GtkOrientation orientation, int forSize, int* least, int* natural) {
        *least = *natural = 0;
        if (orientation == GTK_ORIENTATION_HORIZONTAL) {
            int text = 0, ignored = 0;
            gtk_widget_measure(rich.widget(), orientation, -1, &ignored, &text, nullptr, nullptr);
            *natural = text;
            return;
        }
        const int width = forSize < 0 ? 200 : forSize;
        const int textWidth = place(width).second;
        int height = heightOf(rich.widget(), textWidth);
        if (bubble) {
            int ignored = 0;
            gtk_widget_measure(bubble, GTK_ORIENTATION_VERTICAL, textWidth, &ignored, nullptr, nullptr, nullptr);
            height += 2 * BUBBLE_Y[narrow()];
        }
        if (working) {
            height += (height ? WORKING_GAP : 0) + heightOf(working, width);
        }
        *least = *natural = height;
    }

    static int heightOf(GtkWidget* widget, int width) {
        int least = 0, natural = 0;
        gtk_widget_measure(widget, GTK_ORIENTATION_HORIZONTAL, -1, &least, nullptr, nullptr, nullptr);
        gtk_widget_measure(widget, GTK_ORIENTATION_VERTICAL, std::max(width, least), nullptr, &natural, nullptr,
                           nullptr);
        return natural;
    }

    void allocate(int width, int height) {
        const bool rtl = gtk_widget_get_direction(root.get()) == GTK_TEXT_DIR_RTL;
        const auto put = [&](GtkWidget* child, int x, int y, int w, int h) {
            const GtkAllocation at{rtl ? width - x - w : x, y, w, h};
            gtk_widget_size_allocate(child, &at, -1);
        };
        const auto [x, textWidth] = place(width);
        const int textHeight = heightOf(rich.widget(), textWidth);
        int y = 0;
        if (bubble) {
            const int sides = BUBBLE_X[narrow()], above = BUBBLE_Y[narrow()];
            int ignored = 0;
            gtk_widget_measure(bubble, GTK_ORIENTATION_VERTICAL, textWidth, &ignored, nullptr, nullptr, nullptr);
            put(bubble, x - sides, 0, textWidth + 2 * sides, textHeight + 2 * above);
            put(rich.widget(), x, above, textWidth, textHeight);
            y = textHeight + 2 * above;
        } else {
            put(rich.widget(), 0, 0, textWidth, textHeight);
            y = textHeight;
        }
        if (working) {
            const int h = heightOf(working, width);
            y += y ? WORKING_GAP : 0;
            put(working, 0, y, width, std::max(h, height - y));
        }
    }

    const BlockHost& host;
    xoj::util::WidgetSPtr root;
    GtkWidget* bubble = nullptr;
    GtkWidget* working = nullptr;
    RichText rich;
    Item shown;
    int measuredFor = -1;
    int longest = 0;
};

// ------------------------------------------------------------------------------------------------- the view

class MessagesWidget final: public BlockWidget {
public:
    explicit MessagesWidget(BlockHost& host):
            host(host), scroller(gtk_scrolled_window_new(), xoj::util::adopt), column(newScrollColumn()) {
        auto* window = GTK_SCROLLED_WINDOW(scroller.get());
        gtk_scrolled_window_set_policy(window, GTK_POLICY_EXTERNAL, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_min_content_height(window, MIN_SCROLLING_HEIGHT);
        gtk_scrolled_window_set_child(window, column);
        gtk_widget_add_css_class(scroller.get(), "blocks-scroller");
        gtk_widget_add_css_class(scroller.get(), "blocks-messages");
        setStaleCallback(column, [this]() { later(); });
        addMenu();
    }
    ~MessagesWidget() override {
        setStaleCallback(column, {});
        if (menu) {
            gtk_widget_unparent(menu);
        }
    }

    GtkWidget* widget() const override { return scroller.get(); }
    bool takesKeyboard() const override { return true; }
    void update(const Block& now) override;
    std::string takeNews() override;

private:
    struct Entry {
        Item item;
        std::unique_ptr<Message> message;
    };
    /// Makes or refreshes the message, so that it shows its item
    void build(Entry& entry) {
        if (!entry.message) {
            entry.message = std::make_unique<Message>(entry.item, host);
        } else if (entry.message->item() != entry.item) {
            entry.message->apply(entry.item);
            rowChanged(column, entry.message->widget());
        }
    }
    bool isDone(const Entry& entry) const { return entry.message && entry.message->item() == entry.item; }
    void arrange();
    void later();
    /// One step of the work which is left. @return whether there is more
    bool work();
    GtkWidget* note(GtkWidget*& label, const std::string& text);
    void addMenu();
    void openMenu(Message& message, double x, double y);
    void copy();

    BlockHost& host;
    xoj::util::WidgetSPtr scroller;
    GtkWidget* column;
    std::vector<Entry> entries;
    bool older = false;
    std::string emptyText;
    xoj::util::WidgetSPtr emptyLabel, olderLabel;
    xoj::util::GSourceURef pending;
    /// The ids of the messages of others which were complete when they were seen last
    std::unordered_set<std::string> told;
    std::string news;
    bool first = true;
    GtkWidget* menu = nullptr;
    std::string menuFor;  ///< The id of the message
};

class Messages final: public Block {
public:
    explicit Messages(Spec spec): spec(std::move(spec)) {}
    std::unique_ptr<BlockWidget> makeWidget(BlockHost& host, const std::string&,
                                            const std::shared_ptr<BlockState>&) const override {
        return std::make_unique<MessagesWidget>(host);
    }
    Traits traits() const override {
        Traits traits;
        traits.growsDown = traits.shrinks = traits.wantsWidth = traits.fillsWidth = traits.takesEnd = true;
        traits.fitsInRow = false;
        traits.stepsAfter = 1;
        return traits;
    }

    const Spec spec;
};

void MessagesWidget::update(const Block& now) {
    const Spec& spec = static_cast<const Messages&>(now).spec;
    gtk_accessible_update_property(GTK_ACCESSIBLE(column), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   spec.name.empty() ? _("Messages") : spec.name.c_str(), -1);

    std::unordered_map<std::string, Entry> before;
    before.reserve(entries.size());
    for (Entry& entry: entries) {
        std::string id = entry.item.id;
        before.emplace(std::move(id), std::move(entry));
    }
    entries.clear();
    entries.reserve(spec.items.size());
    std::string newest;
    for (const Item& item: spec.items) {
        Entry entry;
        if (const auto old = before.find(item.id); old != before.end() && old->second.item.own == item.own) {
            entry = std::move(old->second);
            before.erase(old);
        }
        entry.item = item;
        // What a screen reader is to say: once, when it is complete
        if (!item.own) {
            if (item.busy) {
                told.erase(item.id);
            } else if (told.insert(item.id).second && !first) {
                newest = item.id;
            }
        }
        entries.push_back(std::move(entry));
    }
    for (const auto& [id, gone]: before) {
        told.erase(id);
    }
    older = spec.older;
    emptyText = spec.empty;
    first = false;

    // The newest ones at once: they are in sight. The rest while there is nothing else to do
    size_t letters = 0, count = 0;
    for (size_t i = entries.size(); i-- > 0 && count < FIRST_MESSAGES; ++count) {
        if (count >= FIRST_LEAST && letters >= FIRST_LETTERS) {
            break;
        }
        letters += entries[i].item.text.size();
        build(entries[i]);
    }
    for (Entry& entry: entries) {
        if (entry.item.id == newest && !newest.empty()) {
            build(entry);
            const std::string said = entry.message->text().plainText();
            if (!said.empty()) {
                const auto* end = g_utf8_strlen(said.c_str(), -1) > MAX_SAID ?
                                          g_utf8_offset_to_pointer(said.c_str(), MAX_SAID) :
                                          said.c_str() + said.size();
                news = (entry.item.name.empty() ? "" : entry.item.name + ": ") +
                       std::string(said.c_str(), static_cast<size_t>(end - said.c_str()));
            }
        }
    }
    arrange();
    if (std::any_of(entries.begin(), entries.end(), [&](const Entry& e) { return !isDone(e); })) {
        later();
    }
    // Those which are gone go only now: arrange() has taken their widgets out
}

std::string MessagesWidget::takeNews() { return std::exchange(news, {}); }

GtkWidget* MessagesWidget::note(GtkWidget*& label, const std::string& text) {
    if (!label) {
        label = newReadingLabel(false);
        gtk_widget_add_css_class(label, "blocks-dimmed");
        gtk_label_set_xalign(GTK_LABEL(label), 0);
    }
    gtk_label_set_text(GTK_LABEL(label), text.c_str());
    return label;
}

void MessagesWidget::arrange() {
    std::vector<Row> rows;
    rows.reserve(entries.size() + 1);
    if (entries.empty()) {
        GtkWidget* label = emptyLabel.get();
        if (!label) {
            note(label, emptyText);
            emptyLabel = xoj::util::WidgetSPtr(label, xoj::util::adopt);
        }
        rows.push_back({note(label, emptyText), 0});
    }
    const bool allMade = std::all_of(entries.begin(), entries.end(), [](const Entry& e) { return e.message != nullptr; });
    if (older && allMade) {
        GtkWidget* label = olderLabel.get();
        if (!label) {
            note(label, _("Older messages are not shown"));
            olderLabel = xoj::util::WidgetSPtr(label, xoj::util::adopt);
        }
        rows.push_back({label, 0});
    }
    bool ownBefore = false;
    for (const Entry& entry: entries) {
        const bool own = entry.item.own;
        if (entry.message) {
            const int gap = !own ? ANSWER_GAP : ownBefore ? SAME_GAP : EXCHANGE_GAP;
            rows.push_back({entry.message->widget(), gap});
        }
        ownBefore = own;
    }
    setRows(column, rows);
}

void MessagesWidget::later() {
    if (!pending) {
        // After the frame which is due
        pending = g_idle_add_full(
                G_PRIORITY_DEFAULT_IDLE,
                +[](gpointer d) -> gboolean {
                    auto* self = static_cast<MessagesWidget*>(d);
                    if (self->work()) {
                        return G_SOURCE_CONTINUE;
                    }
                    self->pending.consume();
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
}

bool MessagesWidget::work() {
    const gint64 begin = g_get_monotonic_time();
    const gint64 deadline = begin + STEP;
    std::vector<Message*> made;
    bool left = false;
    for (size_t i = entries.size(); i-- > 0;) {
        if (isDone(entries[i])) {
            continue;
        }
        if (!made.empty() && g_get_monotonic_time() >= deadline) {
            left = true;
            break;
        }
        build(entries[i]);
        made.push_back(entries[i].message.get());
        // Its height now, so that the frame has nothing left to do for it
        arrange();
        prepareRow(column, entries[i].message->widget());
    }
    left = measureStale(column, deadline) || left;
    longestStep = std::max(longestStep, static_cast<double>(g_get_monotonic_time() - begin) / 1000);
    return left;
}

void MessagesWidget::addMenu() {
    GtkGesture* press = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(press), GDK_BUTTON_SECONDARY);
    // Before the label, which has a menu of its own
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(press), GTK_PHASE_CAPTURE);
    g_signal_connect(press, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double x, double y, gpointer d) {
                         auto* self = static_cast<MessagesWidget*>(d);
                         for (GtkWidget* w = gtk_widget_pick(self->column, x, y, GTK_PICK_DEFAULT); w;
                              w = gtk_widget_get_parent(w)) {
                             if (Message* message = Message::of(w)) {
                                 gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
                                 self->openMenu(*message, x, y);
                                 return;
                             }
                         }
                     }),
                     this);
    gtk_widget_add_controller(column, GTK_EVENT_CONTROLLER(press));

    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType state,
                                    gpointer d) -> gboolean {
                         auto* self = static_cast<MessagesWidget*>(d);
                         if (key != GDK_KEY_Menu && !(key == GDK_KEY_F10 && (state & GDK_SHIFT_MASK))) {
                             return false;
                         }
                         GtkWidget* row = lastRowInSight(self->column);
                         Message* message = row ? Message::of(row) : nullptr;
                         graphene_rect_t bounds;
                         if (!message || !gtk_widget_compute_bounds(row, self->column, &bounds)) {
                             return false;
                         }
                         self->openMenu(*message, bounds.origin.x + bounds.size.width / 2,
                                        std::max(0.0F, bounds.origin.y));
                         return true;
                     }),
                     this);
    gtk_widget_add_controller(column, keys);

    GSimpleActionGroup* actions = g_simple_action_group_new();
    GSimpleAction* action = g_simple_action_new("copy", nullptr);
    g_signal_connect(action, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant*, gpointer d) {
                         static_cast<MessagesWidget*>(d)->copy();
                     }),
                     this);
    g_action_map_add_action(G_ACTION_MAP(actions), G_ACTION(action));
    g_object_unref(action);
    gtk_widget_insert_action_group(column, "message", G_ACTION_GROUP(actions));
    g_object_unref(actions);
}

void MessagesWidget::openMenu(Message& message, double x, double y) {
    menuFor = message.item().id;
    if (!menu) {
        GMenu* model = g_menu_new();
        g_menu_append(model, _("Copy"), "message.copy");
        menu = gtk_popover_menu_new_from_model(G_MENU_MODEL(model));
        g_object_unref(model);
        gtk_popover_set_has_arrow(GTK_POPOVER(menu), false);
        gtk_widget_set_halign(menu, GTK_ALIGN_START);
        gtk_widget_set_parent(menu, scroller.get());
    }
    // In the coordinates of the parent
    graphene_point_t at{static_cast<float>(x), static_cast<float>(y)}, in = at;
    if (!gtk_widget_compute_point(column, scroller.get(), &at, &in)) {
        in = at;
    }
    const GdkRectangle where{static_cast<int>(in.x), static_cast<int>(in.y), 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(menu), &where);
    gtk_popover_popup(GTK_POPOVER(menu));
}

void MessagesWidget::copy() {
    for (const Entry& entry: entries) {
        if (entry.item.id == menuFor && entry.message) {
            const std::string marked = entry.message->text().markedText();
            gdk_clipboard_set_text(gtk_widget_get_clipboard(column),
                                   marked.empty() ? entry.item.text.c_str() : marked.c_str());
        }
    }
}

// ------------------------------------------------------------------------------------------------- reading

struct From {
    const char* name;
    bool own;
};
constexpr From SENDERS[] = {{"user", true}};

/// The options of a message. A further one is a line in this table
struct MessageOption {
    void (*read)(BlockReader& reader, Item& item);
};
const MessageOption OPTIONS[] = {
        {[](BlockReader& reader, Item& item) {
            const auto text = reader.source.takeText("text", MAX_LETTERS, true);
            reader.require(text.has_value(), "a message needs \"text\"");
            item.text = text.value_or("");
        }},
        {[](BlockReader& reader, Item& item) {
            if (const From* from = reader.takeName("from", SENDERS)) {
                item.own = from->own;
            }
        }},
        {[](BlockReader& reader, Item& item) {
            item.name = reader.source.takeText("name", MAX_NAME, false).value_or("");
        }},
        {[](BlockReader& reader, Item& item) { item.busy = reader.source.takeBool("busy").value_or(false); }},
        {[](BlockReader& reader, Item& item) { item.error = reader.source.takeBool("error").value_or(false); }},
        {[](BlockReader& reader, Item& item) { item.markdown = reader.source.takeBool("markdown").value_or(false); }},
};

std::shared_ptr<Block> readMessages(BlockReader& reader) {
    reader.require(reader.hasOwnId, "the messages need an \"id\"");
    Spec spec;
    spec.name = reader.source.takeText("label", MAX_NAME, false).value_or("");
    spec.empty = reader.source.takeText("empty", MAX_EMPTY, false).value_or(_("Nothing here"));
    const size_t count = reader.source.countItems("items").value_or(0);
    // From the end: what is too old is not even read
    size_t letters = 0;
    std::unordered_set<std::string> ids;
    for (size_t i = count; i-- > 0;) {
        if (spec.items.size() == MAX_MESSAGES || letters >= MAX_ALL_LETTERS) {
            spec.older = true;
            break;
        }
        const std::string where = "message " + std::to_string(i + 1) + ": ";
        Item item;
        try {
            auto source = reader.source.item("items", i);
            BlockReader::Totals totals;
            BlockReader one(*source, totals, "", "", 0, false);
            const auto id = source->takeId();
            one.require(id.has_value(), "a message needs an \"id\"");
            item.id = id.value_or("");
            for (const MessageOption& option: OPTIONS) {
                option.read(one, item);
            }
            if (const auto unknown = source->unknownOption()) {
                BlockReader::fail("a message has no option \"" + BlockReader::shortened(*unknown) + "\"");
            }
            if (one.getMissing()) {
                BlockReader::fail(*one.getMissing());
            }
            if (!ids.insert(item.id).second) {
                BlockReader::fail("there is another message with this id");
            }
        } catch (const form::FormError& e) {
            BlockReader::fail(where + e.what());
        }
        letters += static_cast<size_t>(g_utf8_strlen(item.text.c_str(), -1));
        spec.items.push_back(std::move(item));
    }
    std::reverse(spec.items.begin(), spec.items.end());
    return std::make_shared<Messages>(std::move(spec));
}

}  // namespace

size_t countBubbleMeasures() { return bubbleMeasures; }
double takeLongestIdleStep() { return std::exchange(longestStep, 0); }

const BlockKind MESSAGES_BLOCK = {"messages", readMessages};

}  // namespace xoj::blocks
