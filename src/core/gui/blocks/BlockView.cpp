/*
 * Xournal++
 *
 * Shows the blocks of a panel: compares them by id and kind
 *
 * @license GNU GPLv2 or later
 */

#include "BlockView.h"

#include <utility>  // for move

#include "util/Assert.h"  // for xoj_assert

#include "BlockContents.h"  // for BlockContents, keyOf

namespace xoj::blocks {

namespace {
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
        root(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), xoj::util::adopt) {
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
    GtkBox* box = GTK_BOX(root.get());
    arrange(box, content ? std::span(&content, 1) : std::span<const std::shared_ptr<const Block>>(), seen);
    for (auto it = widgets.begin(); it != widgets.end();) {
        if (seen.contains(it->first)) {
            ++it;
            continue;
        }
        GtkWidget* widget = it->second.widget->widget();
        if (GtkWidget* parent = gtk_widget_get_parent(widget)) {
            gtk_box_remove(GTK_BOX(parent), widget);
        }
        it = widgets.erase(it);
    }
    shown = content;

    if (hadKeyboard && focusOf(root.get()) != focus) {
        // Moving a widget takes the keyboard from it
        if (!seen.contains(focused) || !isInside(focus, root.get()) || !gtk_widget_grab_focus(focus)) {
            lostKeyboard();
        }
    }
}

GtkWidget* BlockView::show(const std::shared_ptr<const Block>& block, std::unordered_set<std::string>& seen) {
    const std::string key = keyOf(*block);
    seen.insert(key);
    Shown& entry = widgets[key];
    auto state = contents->getState(*block);
    if (!entry.widget || entry.state != state) {
        if (entry.widget) {
            if (GtkWidget* parent = gtk_widget_get_parent(entry.widget->widget())) {
                gtk_box_remove(GTK_BOX(parent), entry.widget->widget());
            }
        }
        entry = {block->makeWidget(*this, state), std::move(state), nullptr};
    }
    BlockWidget& widget = *entry.widget;
    widget.update(*block);
    entry.block = block.get();
    if (GtkBox* box = widget.childBox()) {
        arrange(box, block->children(), seen);
    }
    return widget.widget();
}

void BlockView::arrange(GtkBox* box, std::span<const std::shared_ptr<const Block>> blocks,
                        std::unordered_set<std::string>& seen) {
    GtkWidget* before = nullptr;
    for (const auto& block: blocks) {
        GtkWidget* widget = show(block, seen);
        // Only what is not at its place is moved
        GtkWidget* there = before ? gtk_widget_get_next_sibling(before) : gtk_widget_get_first_child(GTK_WIDGET(box));
        if (gtk_widget_get_parent(widget) != GTK_WIDGET(box)) {
            const xoj::util::WidgetSPtr held(widget, xoj::util::ref);
            if (GtkWidget* parent = gtk_widget_get_parent(widget)) {
                gtk_box_remove(GTK_BOX(parent), widget);
            }
            gtk_box_insert_child_after(box, widget, before);
        } else if (there != widget) {
            gtk_box_reorder_child_after(box, widget, before);
        }
        before = widget;
    }
}

bool BlockView::focusFirst(GtkWidget* from) {
    for (const auto& [key, entry]: widgets) {
        if (entry.widget->widget() == from && entry.widget->takesKeyboard() &&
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
