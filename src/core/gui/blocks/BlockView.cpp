/*
 * Xournal++
 *
 * Shows the blocks of a panel: compares them by id and kind
 *
 * @license GNU GPLv2 or later
 */

#include "BlockView.h"

#include <utility>  // for move
#include <vector>   // for vector

#include <gtk/gtk.h>
#ifdef GDK_WINDOWING_X11
#include <gdk/x11/gdkx.h>  // for gdk_x11_get_server_time
#endif

#include "gui/form/FieldRow.h"     // for FieldRow
#include "gui/form/FormItem.h"     // for FormItem
#include "gui/widgets/HeldKeys.h"  // for HeldKeys
#include "util/Assert.h"           // for xoj_assert
#include "util/GtkUtil.h"          // for announce

#include "BlockContents.h"  // for BlockContents, keyOf
#include "ButtonKeys.h"     // for ButtonKeys
#include "Colors.h"         // for useColors
#include "Layout.h"         // for PANEL_HANDLE

namespace xoj::blocks {

/**
 * X11 only. A text which leaves its box gives up what is marked (PRIMARY), and takes it again when it is marked anew.
 * The server tells of the giving up later, and GTK ignores that only if it happened before the taking, by a clock of
 * milliseconds. If both were in one, GTK believes that another program has the selection now, and the mark is gone. So
 * the mark is given back in a later millisecond.
 */
void letServerTimePass([[maybe_unused]] GtkWidget* widget) {
#ifdef GDK_WINDOWING_X11
    GtkNative* native = gtk_widget_get_native(widget);
    GdkSurface* surface = native ? gtk_native_get_surface(native) : nullptr;
    if (!surface || !GDK_IS_X11_SURFACE(surface)) {
        return;
    }
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS  // With the X11 backend, since GTK 4.18
            const guint32 given = gdk_x11_get_server_time(surface);
    // Bounded: the clock of a server goes on, but nothing is to hang if one does not
    for (int i = 0; i < 100 && gdk_x11_get_server_time(surface) == given; ++i) {
        g_usleep(100);
    }
    G_GNUC_END_IGNORE_DEPRECATIONS
#endif
}

namespace {
/// Set on the widget of each block
constexpr const char* BLOCK = "xoj-block";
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
        holder(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0)),
        laidOutFor(widthClass(panelWidth)) {
    // Not NEVER: what is too wide is cut, and does not push the sidebar
    auto* scroller = GTK_SCROLLED_WINDOW(root.get());
    gtk_scrolled_window_set_policy(scroller, GTK_POLICY_EXTERNAL, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(scroller, holder);
    useColors();
    gtk_widget_add_css_class(root.get(), "blocks-scroller");
    gtk_widget_set_vexpand(root.get(), true);
    addKeys();
    xoj_assert(!contents->changed);
    contents->changed = [this]() { scheduleUpdate(); };
    contents->valueSet = [this](const std::string& key) {
        if (const auto found = widgets.find(key); found != widgets.end()) {
            found->second.widget->refresh();
        }
    };
    contents->isTypedIn = [this](const std::string& key) {
        const auto found = widgets.find(key);
        GtkWidget* focus = focusOf(root.get());
        return found != widgets.end() && gtk_widget_get_mapped(root.get()) &&
               (GTK_IS_EDITABLE(focus) || GTK_IS_TEXT_VIEW(focus)) && isInside(focus, found->second.widget->widget());
    };
    // A panel which is hidden waits for nobody: what waits is shown
    g_signal_connect(root.get(), "unmap", G_CALLBACK(+[](GtkWidget*, gpointer d) {
                         auto* self = static_cast<BlockView*>(d);
                         if (self->waiting) {
                             self->waiting =
                                     g_idle_add_full(G_PRIORITY_HIGH_IDLE, &BlockView::updateLater, self, nullptr);
                         }
                     }),
                     this);
    g_signal_connect(root.get(), "map",
                     G_CALLBACK(+[](GtkWidget*, gpointer self) { static_cast<BlockView*>(self)->scheduleUpdate(); }),
                     this);
    update();
}

BlockView::~BlockView() {
    contents->changed = {};
    contents->valueSet = {};
    contents->isTypedIn = {};
    g_signal_handlers_disconnect_by_data(root.get(), this);
}

namespace {
void resizeAll(GtkWidget* widget) {
    gtk_widget_queue_resize(widget);
    for (GtkWidget* c = gtk_widget_get_first_child(widget); c; c = gtk_widget_get_next_sibling(c)) {
        resizeAll(c);
    }
}
}  // namespace

void BlockView::notePanelWidth(int width) {
    panelWidth = width;
    // This is inside of a layout: what was measured by the old width is asked anew afterwards, also the blocks which
    // GTK would not ask again because their own size stays
    if (!relayout && widthClass(width) != laidOutFor) {
        relayout = g_idle_add_full(
                G_PRIORITY_HIGH_IDLE,
                +[](gpointer d) -> gboolean {
                    auto* self = static_cast<BlockView*>(d);
                    self->relayout.consume();
                    // The last width: one layout measures at several
                    if (widthClass(self->panelWidth) != self->laidOutFor) {
                        self->laidOutFor = widthClass(self->panelWidth);
                        // In a narrow panel there is less room inside of the fields, see the style sheet
                        if (self->laidOutFor == widthClass(0)) {
                            gtk_widget_add_css_class(self->holder, "blocks-narrow");
                        } else {
                            gtk_widget_remove_css_class(self->holder, "blocks-narrow");
                        }
                        for (const auto& [key, entry]: self->widgets) {
                            entry.widget->forgetLayout();
                        }
                        resizeAll(self->holder);
                    }
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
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
    gtk_widget_add_controller(holder, press);
    xoj::gui::HeldKeys::watch(holder);
    buttonKeys = std::make_unique<ButtonKeys>(
            holder,
            [this](guint key) {
                std::string found;
                const std::function<void(const Block&)> search = [&](const Block& block) {
                    if (found.empty() && block.shortcut() == key) {
                        found = keyOf(block);
                    }
                    for (const auto& child: block.children()) {
                        search(*child);
                    }
                };
                if (const auto& content = contents->getContent()) {
                    search(*content);
                }
                return found;
            },
            [this](const std::string& block) { activate(block); });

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
    // Only what presses or turns something is stopped here: a list asks for itself, and text takes repeats
    GtkWidget* focus = focusOf(root.get());
    return (GTK_IS_BUTTON(focus) || GTK_IS_SWITCH(focus)) && xoj::gui::HeldKeys::isPress(key) &&
           xoj::gui::HeldKeys::isRepeat(root.get(), key);
}

void BlockView::activate(const std::string& key) {
    // From the main loop: what is called may take this view away
    alive.post([this, key]() {
        const auto held = contents;  // What is called may take this view away
        commitFields();
        // What waits to hear of a value is called before the fields are asked, and what it does is shown
        const auto stillHere = alive.token();
        held->flush();
        if (!stillHere) {
            return;
        }
        if (pending) {
            pending.cancel();
            update();
        }
        const Block* block = held->find(key);
        // A disabled button does nothing, and so asks no field
        if (!block || (block->needsValid() && block->action() && !validateFields())) {
            return;
        }
        held->activate(key);
    });
}

void BlockView::userChanged(const std::string& key, const json::Value& value, const form::PickedFile* picked) {
    contents->userChanged(key, value, picked);
}

void BlockView::userLeft(const std::string& key) { contents->userLeft(key); }

json::Object BlockView::values() const { return contents->values(); }

void BlockView::forEachField(const Block& block, const std::function<void(form::FormItem&)>& fn) const {
    const auto found = widgets.find(keyOf(block));
    if (found != widgets.end()) {
        if (form::FormItem* item = found->second.widget->item()) {
            fn(*item);
        }
    }
    for (const auto& child: block.children()) {
        forEachField(*child, fn);
    }
}

void BlockView::recheckFields() {
    if (shown) {
        const json::Object all = values();
        forEachField(*shown, [&all](form::FormItem& item) { item.recheck(all); });
    }
}

void BlockView::commitFields() {
    if (shown) {
        forEachField(*shown, [](form::FormItem& item) { item.getRow().commit(); });
    }
}

bool BlockView::validateFields() {
    if (!shown) {
        return true;
    }
    const json::Object all = values();
    form::FormItem* first = nullptr;
    forEachField(*shown, [&](form::FormItem& item) {
        // The user cannot fill in what is disabled
        if (gtk_widget_is_sensitive(item.getRow().getWidget()) && !item.validate(all) && !first) {
            first = &item;
        }
    });
    if (first) {
        first->goTo();
    }
    return !first;
}

void BlockView::giveRequestedFocus() {
    if (!gtk_widget_get_mapped(root.get())) {
        return;
    }
    const std::string key = contents->takeFocusRequest();
    const auto found = widgets.find(key);
    if (found != widgets.end()) {
        focusFirst(found->second.widget->widget());
    }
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

gboolean BlockView::updateLater(gpointer d) {
    auto* self = static_cast<BlockView*>(d);
    self->waiting.consume();
    self->update();
    return G_SOURCE_REMOVE;
}

bool BlockView::wouldDisturb(const Fates& fates) const {
    for (const auto& [key, entry]: widgets) {
        const auto fate = fates.find(key);
        // A block which goes for good ends what the user was at
        if (fate != fates.end() && fate->second != Fate::STAYS && entry.widget->isBusy()) {
            return true;
        }
    }
    return false;
}

void BlockView::update() {
    const auto content = contents->getContent();
    const Fates fates = decide(content.get());
    // What the user is at is not ended by a block which moves: the newest content is shown afterwards
    if (gtk_widget_get_mapped(root.get()) && wouldDisturb(fates)) {
        constexpr guint ASK_AGAIN_MS = 100;
        if (!waiting) {
            waiting = g_timeout_add(ASK_AGAIN_MS, &BlockView::updateLater, this);
        }
        return;
    }
    waiting.cancel();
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
    std::function<bool()> giveBack = [focus]() -> bool { return gtk_widget_grab_focus(focus); };
    // Only for a block which goes to another place: the others are left as they are
    if (const auto fate = fates.find(focused);
        focusedWidget && fate != fates.end() && (fate->second == Fate::MOVES || fate->second == Fate::CARRIED)) {
        giveBack = widgets.at(focused).widget->keepKeyboard(focus);
    }
    // A widget which is made anew takes over what the user has typed into the old one
    std::optional<std::string> unfinished;
    if (const auto fate = fates.find(focused); focusedWidget && fate != fates.end() && fate->second == Fate::MADE) {
        unfinished = widgets.at(focused).widget->takeUnfinished();
    }
    takeOut(fates);
    std::erase_if(widgets, [&](const auto& entry) {
        const auto fate = fates.find(entry.first);
        return fate == fates.end() || fate->second == Fate::MADE;
    });
    arrange(GTK_BOX(holder), "", content ? std::span(&content, 1) : std::span<const std::shared_ptr<const Block>>(),
            Align::FILL);
    // The handle of the sidebar lies over the end of the panel: what has room at its edges keeps out of it
    gtk_widget_set_margin_end(root.get(), content && content->hasEdges() ? PANEL_HANDLE : 0);
    shown = content;
    if (content && gtk_widget_get_mapped(root.get())) {
        sayNews(*content);
    }

    if (unfinished) {
        widgets.at(focused).widget->resume(*unfinished);
    }
    recheckFields();
    if (!hadKeyboard) {
        giveRequestedFocus();
        return;
    }
    const auto fate = fates.find(focused);
    // A block which needs another widget keeps the keyboard. Its widget may also have others inside than before: a
    // list, other rows
    if (fate != fates.end() && fate->second == Fate::MADE && focusFirst(widgets.at(focused).widget->widget())) {
        giveRequestedFocus();
        return;
    }
    if (fate == fates.end() || fate->second == Fate::MADE || !isInside(focus, root.get())) {
        lostKeyboard();
        giveRequestedFocus();
        return;
    }
    if (fate->second != Fate::STAYS) {
        // GTK still names it, but takes the keyboard away later: it has to be taken anew
        gtk_root_set_focus(gtk_widget_get_root(root.get()), nullptr);
    }
    if (focusOf(root.get()) != focus) {
        letServerTimePass(root.get());
        if (!giveBack()) {
            lostKeyboard();
        }
    }
    giveRequestedFocus();
}

BlockView::Fates BlockView::decide(const Block* content) const {
    Fates fates;
    const std::function<void(const Block&, const std::string&, Fate)> visit = [&](const Block& block,
                                                                                  const std::string& in, Fate box) {
        const std::string key = keyOf(block);
        const auto now = widgets.find(key);
        Fate fate = Fate::MADE;
        if (now != widgets.end() && now->second.state == contents->getState(block) && now->second.widget->fits(block)) {
            fate = now->second.in != in || box == Fate::MADE ? Fate::MOVES :
                   box == Fate::STAYS                        ? Fate::STAYS :
                                                               Fate::CARRIED;
        }
        fates.emplace(key, fate);
        for (const auto& child: block.children()) {
            visit(*child, key, fate);
        }
    };
    if (content) {
        visit(*content, "", Fate::STAYS);
    }
    return fates;
}

void BlockView::takeOut(const Fates& fates) {
    for (const auto& [key, entry]: widgets) {
        const auto fate = fates.find(key);
        if (fate == fates.end() || fate->second == Fate::MOVES || fate->second == Fate::MADE) {
            GtkWidget* widget = entry.widget->widget();
            gtk_box_remove(GTK_BOX(gtk_widget_get_parent(widget)), widget);
        }
    }
}

void BlockView::sayNews(const Block& block) {
    if (const std::string news = widgets.at(keyOf(block)).widget->takeNews(); !news.empty()) {
        xoj::util::gtk::announce(root.get(), news.c_str());
    }
    for (const auto& child: block.children()) {
        sayNews(*child);
    }
}

GtkWidget* BlockView::show(const std::shared_ptr<const Block>& block, const std::string& in) {
    const std::string key = keyOf(*block);
    Shown& entry = widgets[key];  // Stays where it is while others are added
    entry.in = in;
    if (!entry.widget) {
        entry.state = contents->getState(*block);
        entry.widget = block->makeWidget(*this, key, entry.state);
        g_object_set_data_full(G_OBJECT(entry.widget->widget()), BLOCK, g_strdup(key.c_str()), g_free);
    }
    BlockWidget& widget = *entry.widget;
    widget.update(*block);
    if (GtkBox* box = widget.childBox()) {
        arrange(box, key, block->children(), widget.childAlign());
    }
    return widget.widget();
}

void BlockView::arrange(GtkBox* box, const std::string& in, std::span<const std::shared_ptr<const Block>> blocks,
                        Align align) {
    GtkWidget* before = nullptr;
    for (const auto& block: blocks) {
        GtkWidget* widget = show(block, in);
        widgets.at(keyOf(*block)).widget->setAlign(align);
        // Only what is not at its place is moved. A button which is held down while its place changes is not clicked:
        // it is not under the pointer any more, and GTK gives the press up when a widget leaves its box
        GtkWidget* there = before ? gtk_widget_get_next_sibling(before) : gtk_widget_get_first_child(GTK_WIDGET(box));
        if (!gtk_widget_get_parent(widget)) {  // It is new here, see takeOut()
            gtk_box_insert_child_after(box, widget, before);
        } else if (there != widget) {
            gtk_box_reorder_child_after(box, widget, before);
        }
        before = widget;
    }
    std::vector<BlockWidget*> run;
    for (size_t i = 0; i < blocks.size(); ++i) {
        run.push_back(widgets.at(keyOf(*blocks[i])).widget.get());
        if (i + 1 == blocks.size() || blocks[i + 1]->kind != blocks[i]->kind) {
            run.front()->shareLayout(run);
            run.clear();
        }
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
