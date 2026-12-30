/*
 * Xournal++
 *
 * Shows the blocks of a panel: compares them by id and kind
 *
 * @license GNU GPLv2 or later
 */

#include "BlockView.h"

#include <utility>  // for exchange, move

#include "util/Assert.h"   // for xoj_assert
#include "util/GtkUtil.h"  // for announce

#include "BlockContents.h"  // for BlockContents, keyOf
#include "Layout.h"         // for PANEL_HANDLE

namespace xoj::blocks {

namespace {
/// Set on the widget of each block
constexpr const char* BLOCK = "xoj-block";
/// Repeats come at least this often while a key is held
constexpr gint64 REPEAT = G_TIME_SPAN_SECOND;

bool isPress(guint key) {
    return key == GDK_KEY_Return || key == GDK_KEY_KP_Enter || key == GDK_KEY_ISO_Enter || key == GDK_KEY_space ||
           key == GDK_KEY_KP_Space;
}
bool isInside(GtkWidget* widget, GtkWidget* parent) {
    return widget && (widget == parent || gtk_widget_is_ancestor(widget, parent));
}
GtkWidget* focusOf(GtkWidget* widget) {
    GtkRoot* window = gtk_widget_get_root(widget);
    return window ? gtk_root_get_focus(window) : nullptr;
}
}  // namespace

BlockView::BlockView(std::shared_ptr<BlockContents> given, std::function<void()> leave):
        contents(std::move(given)),
        leaveView(std::move(leave)),
        root(gtk_scrolled_window_new(), xoj::util::adopt),
        holder(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0)) {
    // Not NEVER: what is too wide is cut, and does not push the sidebar
    auto* scroller = GTK_SCROLLED_WINDOW(root.get());
    gtk_scrolled_window_set_policy(scroller, GTK_POLICY_EXTERNAL, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(scroller, holder);
    gtk_widget_add_css_class(root.get(), "blocks-scroller");
    gtk_widget_set_vexpand(root.get(), true);
    addKeys();
    xoj_assert(!contents->changed);
    contents->changed = [this]() { scheduleUpdate(); };
    g_signal_connect(root.get(), "map",
                     G_CALLBACK(+[](GtkWidget*, gpointer self) { static_cast<BlockView*>(self)->scheduleUpdate(); }),
                     this);
    update();
}

BlockView::~BlockView() {
    contents->changed = {};
    g_signal_handlers_disconnect_by_data(root.get(), this);
}

void BlockView::addKeys() {
    GtkEventController* press = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(press, GTK_PHASE_CAPTURE);
    g_signal_connect(
            press, "key-pressed",
            G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, gpointer self) -> gboolean {
                return static_cast<BlockView*>(self)->keyPressed(key);
            }),
            this);
    g_signal_connect(press, "key-released",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, gpointer self) {
                         static_cast<BlockView*>(self)->held.erase(key);
                     }),
                     this);
    gtk_widget_add_controller(holder, press);

    GtkEventController* escape = gtk_event_controller_key_new();
    g_signal_connect(
            escape, "key-pressed",
            G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, gpointer self) -> gboolean {
                if (key != GDK_KEY_Escape) {
                    return false;
                }
                static_cast<BlockView*>(self)->leaveView();
                return true;
            }),
            this);
    gtk_widget_add_controller(holder, escape);
}

bool BlockView::keyPressed(guint key) {
    if (!isPress(key)) {
        return false;
    }
    const gint64 now = g_get_monotonic_time();
    const auto [last, first] = held.try_emplace(key, now);
    const bool repeated = !first && now - last->second < REPEAT;
    last->second = now;
    // Noted wherever the keyboard is: it may come to a button while the key is down. Only what presses a button is
    // stopped here: a list has its own way, and text takes repeats
    return repeated && GTK_IS_BUTTON(focusOf(root.get()));
}

void BlockView::activate(const std::string& key) {
    // From the main loop: what is called may take this view away
    alive.post([this, key]() {
        const auto content = contents->getContent();  // Held: the action may set another one
        const Block* block = contents->find(key);
        if (const Action* action = block ? block->action() : nullptr) {
            action->call({});
        }
    });
}

void BlockView::scheduleUpdate() {
    if (!pending && gtk_widget_get_mapped(root.get())) {
        pending = g_idle_add_full(
                G_PRIORITY_HIGH_IDLE,  // Before GTK draws
                +[](gpointer d) -> gboolean {
                    auto* self = static_cast<BlockView*>(d);
                    self->pending.consume();
                    self->update();
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
}

void BlockView::update() {
    const auto content = contents->getContent();
    GtkWidget* focus = focusOf(root.get());
    const bool hadKeyboard = isInside(focus, root.get());
    // The widget of the block which has the keyboard: the innermost one
    std::string focused;
    GtkWidget* focusedWidget = nullptr;
    for (const auto& [key, shownBlock]: widgets) {
        GtkWidget* widget = shownBlock.widget->widget();
        if (hadKeyboard && isInside(focus, widget) && (!focusedWidget || isInside(widget, focusedWidget))) {
            focused = key;
            focusedWidget = widget;
        }
    }
    // Held: GTK drops the last reference of a widget which leaves its box
    const xoj::util::WidgetSPtr held(focus, xoj::util::ref);

    std::unordered_set<std::string> seen;
    GtkBox* box = GTK_BOX(holder);
    const bool moved = takeOut(content, hadKeyboard ? focus : nullptr);
    arrange(box, content ? std::span(&content, 1) : std::span<const std::shared_ptr<const Block>>(), Align::FILL, seen);
    // The handle of the sidebar lies over the end of the panel: what has room at its edges keeps out of it
    gtk_widget_set_margin_end(root.get(), content && content->hasEdges() ? PANEL_HANDLE : 0);
    for (auto it = widgets.begin(); it != widgets.end();) {
        if (seen.contains(it->first)) {
            ++it;
            continue;
        }
        it = widgets.erase(it);
    }
    shown = content;
    if (gtk_widget_get_mapped(root.get())) {
        for (const std::string& text: std::exchange(toSay, {})) {
            xoj::util::gtk::announce(root.get(), text.c_str());
        }
    }

    if (hadKeyboard) {
        // GTK may name a widget which is gone for a while, so whether its block is still there is what counts
        if (!seen.contains(focused) || !isInside(focus, root.get())) {
            lostKeyboard();
        } else {
            if (moved) {
                // GTK still names it, but takes the keyboard away later: it has to be taken anew
                gtk_root_set_focus(gtk_widget_get_root(root.get()), nullptr);
            }
            if (focusOf(root.get()) != focus && !gtk_widget_grab_focus(focus)) {  // Moving takes it away
                lostKeyboard();
            }
        }
    }
}

bool BlockView::takeOut(const std::shared_ptr<const Block>& content, GtkWidget* focus) {
    bool moved = false;
    // The key of the block which is to hold each block. Empty: the view itself
    std::unordered_map<std::string, std::string> wanted;
    const std::function<void(const Block&, const std::string&)> visit = [&](const Block& block,
                                                                            const std::string& in) {
        const std::string key = keyOf(block);
        wanted.emplace(key, in);
        for (const auto& child: block.children()) {
            visit(*child, key);
        }
    };
    if (content) {
        visit(*content, "");
    }
    std::unordered_map<GtkWidget*, std::string> boxes{{holder, ""}};
    for (const auto& [key, entry]: widgets) {
        if (GtkBox* box = entry.widget->childBox()) {
            boxes.emplace(GTK_WIDGET(box), key);
        }
    }
    for (const auto& [key, entry]: widgets) {
        GtkWidget* widget = entry.widget->widget();
        GtkWidget* parent = gtk_widget_get_parent(widget);
        if (!parent) {
            continue;
        }
        if (const auto to = wanted.find(key); to == wanted.end() || to->second != boxes.at(parent)) {
            moved = moved || isInside(focus, widget);
            gtk_box_remove(GTK_BOX(parent), widget);
        }
    }
    return moved;
}

GtkWidget* BlockView::show(const std::shared_ptr<const Block>& block, std::unordered_set<std::string>& seen) {
    const std::string key = keyOf(*block);
    seen.insert(key);
    Shown& entry = widgets[key];  // Stays where it is while others are added
    auto state = contents->getState(*block);
    if (!entry.widget || entry.state != state || !entry.widget->fits(*block)) {
        if (entry.widget) {
            if (GtkWidget* parent = gtk_widget_get_parent(entry.widget->widget())) {
                gtk_box_remove(GTK_BOX(parent), entry.widget->widget());
            }
        }
        entry = {block->makeWidget(*this, key, state), std::move(state)};
        g_object_set_data_full(G_OBJECT(entry.widget->widget()), BLOCK, g_strdup(key.c_str()), g_free);
    }
    BlockWidget& widget = *entry.widget;
    widget.update(*block);
    if (GtkBox* box = widget.childBox()) {
        arrange(box, block->children(), widget.childAlign(), seen);
    }
    return widget.widget();
}

void BlockView::arrange(GtkBox* box, std::span<const std::shared_ptr<const Block>> blocks, Align align,
                        std::unordered_set<std::string>& seen) {
    GtkWidget* before = nullptr;
    for (const auto& block: blocks) {
        GtkWidget* widget = show(block, seen);
        widgets.at(keyOf(*block)).widget->setAlign(align);
        // Only what is not at its place is moved. A button which is held down while its place changes is not clicked:
        // it is not under the pointer any more, and GTK gives the press up when a widget leaves its box
        GtkWidget* there = before ? gtk_widget_get_next_sibling(before) : gtk_widget_get_first_child(GTK_WIDGET(box));
        if (!gtk_widget_get_parent(widget)) {  // takeOut() has seen to it
            gtk_box_insert_child_after(box, widget, before);
        } else if (there != widget) {
            gtk_box_reorder_child_after(box, widget, before);
        }
        before = widget;
    }
}

bool BlockView::focusFirst(GtkWidget* from) {
    if (const auto* key = static_cast<const char*>(g_object_get_data(G_OBJECT(from), BLOCK))) {
        const auto found = widgets.find(key);
        if (found != widgets.end() && found->second.widget->takesKeyboard() && gtk_widget_get_sensitive(from) &&
            gtk_widget_child_focus(from, GTK_DIR_TAB_FORWARD)) {
            return true;
        }
    }
    for (GtkWidget* c = gtk_widget_get_first_child(from); c; c = gtk_widget_get_next_sibling(c)) {
        if (focusFirst(c)) {
            return true;
        }
    }
    return false;
}

void BlockView::lostKeyboard() {
    // Never to the page while there is a block: there each letter is a tool
    if (!focusFirst(root.get())) {
        leaveView();
    }
}

}  // namespace xoj::blocks
