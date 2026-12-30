#include "RowList.h"

#include <algorithm>      // for min
#include <optional>       // for optional
#include <unordered_map>  // for unordered_map
#include <utility>        // for exchange, move

#include "gui/toolbarMenubar/ToolbarIcon.h"  // for newToolbarIcon
#include "util/Assert.h"                     // for xoj_assert
#include "util/GtkUtil.h"                    // for setAccessibleLabel, setTooltipWhenEllipsized
#include "util/PlaceholderString.h"          // for PlaceholderString
#include "util/i18n.h"                       // for _, _F, FS

#include "ListContents.h"  // for ListContents, ListRow

namespace xoj::gui {

namespace {
constexpr int ICON_SIZE = 16;
/// Each change of the list costs GTK a little: with more of them, large parts are replaced at once
constexpr size_t MAX_CHANGES = 100;
constexpr const char* WIDGETS = "xoj-row-widgets";

struct RowWidgets;

/// A row in the list of GTK. It stays the same object as long as the row has its id
struct XojPanelRow {
    GObject parent;
    ListRow* row;
    RowWidgets* shownIn;  ///< nullptr if it is out of sight
};
struct XojPanelRowClass {
    GObjectClass parent;
};
G_DEFINE_TYPE(XojPanelRow, xoj_panel_row, G_TYPE_OBJECT)

void xoj_panel_row_finalize(GObject* object) {
    delete reinterpret_cast<XojPanelRow*>(object)->row;
    G_OBJECT_CLASS(xoj_panel_row_parent_class)->finalize(object);
}
void xoj_panel_row_init(XojPanelRow* self) { self->row = new ListRow(); }
void xoj_panel_row_class_init(XojPanelRowClass* cls) { G_OBJECT_CLASS(cls)->finalize = xoj_panel_row_finalize; }

using RowRef = xoj::util::GObjectSPtr<XojPanelRow>;

RowRef newRow(const ListRow& row) {
    auto* made = static_cast<XojPanelRow*>(g_object_new(xoj_panel_row_get_type(), nullptr));
    *made->row = row;
    return RowRef(made, xoj::util::adopt);
}
RowRef rowAt(GListStore* store, size_t place) {
    return RowRef(static_cast<XojPanelRow*>(g_list_model_get_item(G_LIST_MODEL(store), static_cast<guint>(place))),
                  xoj::util::adopt);
}

/// The widgets which show one row after the other
struct RowWidgets {
    GtkListItem* item;
    XojPanelRow* shown = nullptr;
    GtkWidget* box;
    GtkWidget* icon;
    GtkWidget* label;
    GtkWidget* description;
    GtkWidget* suffix;
    std::string iconName;
    bool wraps = false;  ///< See RowListSpec

    void show(const ListRow& row);
};

void setTextOrHide(GtkWidget* label, const std::string& text) {
    gtk_label_set_text(GTK_LABEL(label), text.c_str());
    gtk_widget_set_visible(label, !text.empty());
}

void RowWidgets::show(const ListRow& row) {
    gtk_widget_set_visible(box, row.checked.has_value());
    gtk_check_button_set_active(GTK_CHECK_BUTTON(box), row.checked.value_or(false));
    xoj::util::gtk::setAccessibleLabel(box, row.label.c_str());
    if (iconName != row.icon) {
        iconName = row.icon;
        xoj::toolbar::setImageIcon(GTK_IMAGE(icon), iconName.c_str());
    }
    gtk_widget_set_visible(icon, !iconName.empty());
    gtk_label_set_text(GTK_LABEL(label), row.label.c_str());
    setTextOrHide(description, row.description);
    setTextOrHide(suffix, row.suffix);
    if (wraps) {
        // A short end is never cut, a long one keeps room for so many letters
        constexpr glong END_LETTERS = 12;
        gtk_label_set_width_chars(GTK_LABEL(suffix),
                                  static_cast<int>(std::min(g_utf8_strlen(row.suffix.c_str(), -1), END_LETTERS)));
    }

    // The keyboard is on the whole row: so this is all that is read
    std::string more;
    const auto add = [&more](const std::string& text) { more += (more.empty() || text.empty() ? "" : ", ") + text; };
    if (row.checked) {
        add(*row.checked ? _("Checked") : _("Not checked"));
    }
    add(row.description);
    add(row.suffix);
    gtk_list_item_set_accessible_label(item, row.label.c_str());
    gtk_list_item_set_accessible_description(item, more.c_str());
}

GtkWidget* newRowLabel() {
    GtkWidget* label = gtk_label_new(nullptr);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    xoj::util::gtk::setTooltipWhenEllipsized(GTK_LABEL(label));
    return label;
}

/// The row to which a widget inside of the list belongs, or nullptr
RowWidgets* widgetsAround(GtkWidget* inside, GtkListView* list) {
    while (inside && gtk_widget_get_parent(inside) != GTK_WIDGET(list)) {
        inside = gtk_widget_get_parent(inside);
    }
    GtkWidget* line = inside ? gtk_widget_get_first_child(inside) : nullptr;
    auto* widgets = line ? static_cast<RowWidgets*>(g_object_get_data(G_OBJECT(line), WIDGETS)) : nullptr;
    return widgets && widgets->shown ? widgets : nullptr;
}

/// The id of the row under the pointer. Empty: there is none, or it is over the box
std::string rowAtPointer(GtkGestureClick* click, double x, double y) {
    GtkWidget* list = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(click));
    GtkWidget* hit = gtk_widget_pick(list, x, y, GTK_PICK_DEFAULT);
    const RowWidgets* widgets = hit ? widgetsAround(hit, GTK_LIST_VIEW(list)) : nullptr;
    if (!widgets || hit == widgets->box || gtk_widget_is_ancestor(hit, widgets->box)) {
        return {};
    }
    return widgets->shown->row->id;
}

}  // namespace

RowList::RowList(std::shared_ptr<ListContents> contents, RowListSpec spec):
        contents(std::move(contents)),
        spec(std::move(spec)),
        widget(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), xoj::util::adopt) {
    emptyLabel = gtk_label_new(this->spec.empty.c_str());
    gtk_label_set_wrap(GTK_LABEL(emptyLabel), true);
    gtk_label_set_wrap_mode(GTK_LABEL(emptyLabel), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_justify(GTK_LABEL(emptyLabel), GTK_JUSTIFY_CENTER);
    gtk_widget_add_css_class(emptyLabel, "dim-label");
    gtk_widget_add_css_class(emptyLabel, "sidebar-list-empty");
    gtk_widget_set_vexpand(emptyLabel, true);
    gtk_box_append(GTK_BOX(widget.get()), emptyLabel);

    makeList();

    notShownLabel = gtk_label_new(nullptr);
    gtk_label_set_wrap(GTK_LABEL(notShownLabel), true);
    gtk_widget_add_css_class(notShownLabel, "dim-label");
    gtk_widget_add_css_class(notShownLabel, "caption");
    gtk_box_append(GTK_BOX(widget.get()), notShownLabel);

    // They tell one list only: a second one would leave the first without news, and take them from it when it goes
    xoj_assert(!this->contents->changed);
    this->contents->changed = [this]() { scheduleUpdate(); };
    g_signal_connect(widget.get(), "map",
                     G_CALLBACK(+[](GtkWidget*, gpointer self) { static_cast<RowList*>(self)->scheduleUpdate(); }),
                     this);
    update();
}

void RowList::setTexts(const std::string& name, const std::string& empty) {
    if (name != spec.name) {
        spec.name = name;
        xoj::util::gtk::setAccessibleLabel(GTK_WIDGET(list), spec.name.c_str());
    }
    if (empty != spec.empty) {
        spec.empty = empty;
        gtk_label_set_text(GTK_LABEL(emptyLabel), spec.empty.c_str());
    }
}

RowList::~RowList() {
    contents->changed = {};
    g_signal_handlers_disconnect_by_data(widget.get(), this);
    g_signal_handler_disconnect(selection.get(), selectionHandler);
    // The rows go now: their widgets may stay as long as an event is being handled
    gtk_list_view_set_model(list, nullptr);
    gtk_list_view_set_factory(list, nullptr);
}

void RowList::makeList() {
    store.reset(g_list_store_new(xoj_panel_row_get_type()), xoj::util::adopt);
    selection.reset(gtk_single_selection_new(G_LIST_MODEL(g_object_ref(store.get()))), xoj::util::adopt);
    gtk_single_selection_set_autoselect(selection.get(), false);
    // A click with Ctrl marks the row as every click does, see updateSelection()
    gtk_single_selection_set_can_unselect(selection.get(), false);
    gtk_single_selection_set_selected(selection.get(), GTK_INVALID_LIST_POSITION);
    selectionHandler = g_signal_connect(
            selection.get(), "notify::selected-item", G_CALLBACK(+[](GObject* selection, GParamSpec*, gpointer d) {
                const auto* row = static_cast<XojPanelRow*>(
                        gtk_single_selection_get_selected_item(GTK_SINGLE_SELECTION(selection)));
                static_cast<RowList*>(d)->contents->noteSelected(row ? row->row->id : "");
            }),
            this);

    GtkListItemFactory* factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup", G_CALLBACK(+[](GtkListItemFactory*, GtkListItem* item, gpointer self) {
                         setupRow(item, static_cast<RowList*>(self));
                     }),
                     this);
    g_signal_connect(factory, "bind",
                     G_CALLBACK(+[](GtkListItemFactory*, GtkListItem* item, gpointer) { bindRow(item); }), nullptr);
    g_signal_connect(factory, "unbind",
                     G_CALLBACK(+[](GtkListItemFactory*, GtkListItem* item, gpointer) { unbindRow(item); }), nullptr);

    list = GTK_LIST_VIEW(gtk_list_view_new(GTK_SELECTION_MODEL(g_object_ref(selection.get())), factory));
    // The arrows go from row to row. Tab goes on to what is below the list, which would be far with many rows
    gtk_list_view_set_tab_behavior(list, GTK_LIST_TAB_ITEM);
    gtk_widget_add_css_class(GTK_WIDGET(list), "navigation-sidebar");
    gtk_widget_add_css_class(GTK_WIDGET(list), "sidebar-list");
    xoj::util::gtk::setAccessibleLabel(GTK_WIDGET(list), spec.name.c_str());

    // Before the list: GTK would mark rows under the pointer if it ran them at the first click, and has other ideas
    // of the space bar
    GtkEventController* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(
            keys, "key-pressed",
            G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType state, gpointer self) -> gboolean {
                return static_cast<RowList*>(self)->keyPressed(key, state);
            }),
            this);
    g_signal_connect(keys, "key-released",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, gpointer self) {
                         static_cast<RowList*>(self)->held.erase(key);
                     }),
                     this);
    gtk_widget_add_controller(GTK_WIDGET(list), keys);

    GtkGesture* click = gtk_gesture_click_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(click), GTK_PHASE_CAPTURE);
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
    g_signal_connect(
            click, "pressed", G_CALLBACK(+[](GtkGestureClick* click, int presses, double x, double y, gpointer self) {
                // The second click of a double click does nothing
                static_cast<RowList*>(self)->pressedRow = presses == 1 ? rowAtPointer(click, x, y) : std::string();
            }),
            this);
    g_signal_connect(click, "released", G_CALLBACK(+[](GtkGestureClick* click, int, double x, double y, gpointer d) {
                         auto* self = static_cast<RowList*>(d);
                         const std::string pressed = std::exchange(self->pressedRow, {});
                         if (!pressed.empty() && pressed == rowAtPointer(click, x, y)) {
                             self->rowClicked(pressed);
                         }
                     }),
                     this);
    gtk_widget_add_controller(GTK_WIDGET(list), GTK_EVENT_CONTROLLER(click));

    scroller = gtk_scrolled_window_new();
    gtk_widget_add_css_class(scroller, "sidebar-scroller");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroller, true);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), GTK_WIDGET(list));
    gtk_box_append(GTK_BOX(widget.get()), scroller);
}

void RowList::setupRow(GtkListItem* item, RowList* self) {
    auto* widgets = new RowWidgets();
    widgets->item = item;
    GtkWidget* line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    g_object_set_data_full(G_OBJECT(line), WIDGETS, widgets, +[](gpointer d) { delete static_cast<RowWidgets*>(d); });

    widgets->box = gtk_check_button_new();
    gtk_widget_set_valign(widgets->box, GTK_ALIGN_CENTER);
    // Space on the row does the same: one stop for the keyboard is enough. A check button which is only not focusable
    // would still answer Tab, and the keyboard would never leave the row
    gtk_widget_set_focusable(widgets->box, false);
    gtk_widget_set_can_focus(widgets->box, false);
    g_signal_connect(widgets->box, "toggled", G_CALLBACK(+[](GtkCheckButton* box, gpointer d) {
                         auto* self = static_cast<RowList*>(d);
                         const RowWidgets* widgets = widgetsAround(GTK_WIDGET(box), self->list);
                         if (widgets && widgets->shown->row->checked &&
                             gtk_check_button_get_active(box) != *widgets->shown->row->checked) {
                             gtk_check_button_set_active(box, *widgets->shown->row->checked);
                             self->boxClicked(*widgets->shown->row);
                         }
                     }),
                     self);
    gtk_box_append(GTK_BOX(line), widgets->box);

    widgets->icon = gtk_image_new();
    gtk_image_set_pixel_size(GTK_IMAGE(widgets->icon), ICON_SIZE);
    gtk_box_append(GTK_BOX(line), widgets->icon);

    GtkWidget* texts = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(texts, true);
    gtk_widget_set_valign(texts, GTK_ALIGN_CENTER);
    widgets->label = newRowLabel();
    widgets->description = newRowLabel();
    gtk_widget_add_css_class(widgets->description, "dim-label");
    gtk_widget_add_css_class(widgets->description, "caption");
    if (self->spec.wraps) {
        for (GtkWidget* l: {widgets->label, widgets->description}) {
            gtk_label_set_wrap(GTK_LABEL(l), true);
            gtk_label_set_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
            gtk_label_set_lines(GTK_LABEL(l), 2);
        }
    }
    gtk_box_append(GTK_BOX(texts), widgets->label);
    gtk_box_append(GTK_BOX(texts), widgets->description);
    gtk_box_append(GTK_BOX(line), texts);

    widgets->suffix = newRowLabel();
    gtk_widget_add_css_class(widgets->suffix, "dim-label");
    gtk_widget_add_css_class(widgets->suffix, "numeric");
    gtk_label_set_max_width_chars(GTK_LABEL(widgets->suffix), 12);
    widgets->wraps = self->spec.wraps;
    gtk_box_append(GTK_BOX(line), widgets->suffix);

    gtk_list_item_set_child(item, line);
    // A double click and Enter: see keyPressed() and rowClicked()
    gtk_list_item_set_activatable(item, false);
}

namespace {
RowWidgets& widgetsOf(GtkListItem* item) {
    return *static_cast<RowWidgets*>(g_object_get_data(G_OBJECT(gtk_list_item_get_child(item)), WIDGETS));
}
}  // namespace

void RowList::bindRow(GtkListItem* item) {
    RowWidgets& widgets = widgetsOf(item);
    auto* row = static_cast<XojPanelRow*>(gtk_list_item_get_item(item));
    widgets.shown = nullptr;  // The box is not turned by a click now
    widgets.show(*row->row);
    widgets.shown = row;
    row->shownIn = &widgets;
}

void RowList::unbindRow(GtkListItem* item) {
    RowWidgets& widgets = widgetsOf(item);
    if (widgets.shown && widgets.shown->shownIn == &widgets) {
        widgets.shown->shownIn = nullptr;
    }
    widgets.shown = nullptr;
}

void RowList::scheduleUpdate() {
    if (!pendingUpdate && gtk_widget_get_mapped(widget.get())) {
        pendingUpdate = g_idle_add_full(
                G_PRIORITY_HIGH_IDLE,  // Before GTK draws
                +[](gpointer d) -> gboolean {
                    auto* self = static_cast<RowList*>(d);
                    self->pendingUpdate.consume();
                    self->update();
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
}

const ListRow* RowList::getFocusedRow() const {
    GtkRoot* root = gtk_widget_get_root(widget.get());
    GtkWidget* focus = root ? gtk_root_get_focus(root) : nullptr;
    const RowWidgets* widgets =
            focus && gtk_widget_is_ancestor(focus, GTK_WIDGET(list)) ? widgetsAround(focus, list) : nullptr;
    return widgets ? widgets->shown->row : nullptr;
}

bool RowList::isInSight(GtkWidget* inside) const {
    graphene_rect_t bounds;
    return gtk_widget_get_mapped(inside) && gtk_widget_compute_bounds(inside, scroller, &bounds) &&
           bounds.origin.y + bounds.size.height > 0 &&
           bounds.origin.y < static_cast<float>(gtk_widget_get_height(scroller));
}

std::optional<size_t> RowList::findFirstVisible() const {
    std::optional<size_t> first;
    float top = 0;
    for (GtkWidget* line = gtk_widget_get_first_child(GTK_WIDGET(list)); line;
         line = gtk_widget_get_next_sibling(line)) {
        const RowWidgets* widgets = widgetsAround(line, list);
        graphene_rect_t bounds;
        if (widgets && gtk_widget_get_mapped(line) && gtk_widget_compute_bounds(line, scroller, &bounds) &&
            bounds.origin.y >= 0 && (!first || bounds.origin.y < top)) {
            first = gtk_list_item_get_position(widgets->item);
            top = bounds.origin.y;
        }
    }
    return first;
}

void RowList::update() {
    ++changes;
    const ListRow* focused = getFocusedRow();
    const std::string focusedId = focused ? focused->id : "";
    const auto seen = findFirstVisible();
    const std::string seenId = seen ? rowAt(store.get(), *seen)->row->id : "";
    // Where the keyboard goes if its row does not keep it
    std::string nextId = focusedId;
    size_t focusedPlace = 0;
    if (focused) {
        GtkWidget* focus = gtk_root_get_focus(gtk_widget_get_root(widget.get()));
        focusedPlace = gtk_list_item_get_position(widgetsAround(focus, list)->item);
        // Bringing its row back into sight would take away what the user looks at
        if (seen && !isInSight(focus)) {
            nextId = seenId;
        }
    }

    g_signal_handler_block(selection.get(), selectionHandler);
    const bool manyWent = replaceRows(seen) > MAX_CHANGES;
    updateSelection();
    g_signal_handler_unblock(selection.get(), selectionHandler);

    const auto& rows = contents->getRows();
    gtk_widget_set_visible(emptyLabel, rows.empty());
    gtk_widget_set_visible(scroller, !rows.empty());
    const size_t notShown = contents->getNotShown();
    gtk_widget_set_visible(notShownLabel, notShown > 0);
    if (notShown > 0) {
        gtk_label_set_text(GTK_LABEL(notShownLabel), FS(_F("{1} more are not shown") % notShown).c_str());
    }

    if (const auto place = manyWent ? contents->find(seenId) : std::nullopt) {
        // GTK keeps the place of a row of its own choice, which may be one of them
        gtk_list_view_scroll_to(list, static_cast<guint>(*place), GTK_LIST_SCROLL_NONE, nullptr);
    }
    if (!focusedId.empty()) {
        if (rows.empty()) {
            (spec.lost ? spec.lost : spec.leave)();
        } else if (const ListRow* now = getFocusedRow(); !now || now->id != focusedId) {
            const size_t place = contents->find(nextId).value_or(std::min(focusedPlace, rows.size() - 1));
            gtk_list_view_scroll_to(list, static_cast<guint>(place), GTK_LIST_SCROLL_FOCUS, nullptr);
        }
    }
    if (const auto place = contents->find(contents->takeRowToShow())) {
        gtk_list_view_scroll_to(list, static_cast<guint>(*place), GTK_LIST_SCROLL_NONE, nullptr);
    }
}

size_t RowList::replaceRows(std::optional<size_t> firstVisible) {
    const auto& rows = contents->getRows();
    const size_t oldCount = g_list_model_get_n_items(G_LIST_MODEL(store.get()));
    std::unordered_map<std::string, size_t> before;
    before.reserve(oldCount);
    for (size_t i = 0; i < oldCount; ++i) {
        before.emplace(rowAt(store.get(), i)->row->id, i);
    }
    std::vector<std::optional<size_t>> oldPlaces;
    std::vector<RowRef> objects;
    oldPlaces.reserve(rows.size());
    objects.reserve(rows.size());
    for (const ListRow& row: rows) {
        const auto old = before.find(row.id);
        if (old == before.end()) {
            oldPlaces.emplace_back();
            objects.push_back(newRow(row));
            continue;
        }
        oldPlaces.emplace_back(old->second);
        objects.push_back(rowAt(store.get(), old->second));
        XojPanelRow& object = *objects.back().get();
        if (*object.row != row) {
            *object.row = row;
            if (RowWidgets* widgets = object.shownIn) {
                widgets->show(row);
            }
        }
    }
    const auto changes = findListChanges(oldCount, oldPlaces, MAX_CHANGES, firstVisible);
    size_t replaced = 0;
    // From the end, so that the places of the others stay right
    for (auto change = changes.rbegin(); change != changes.rend(); ++change) {
        replaced += change->count;
        std::vector<gpointer> added;
        added.reserve(change->newCount);
        for (size_t i = 0; i < change->newCount; ++i) {
            added.push_back(objects[change->newAt + i].get());
        }
        g_list_store_splice(store.get(), static_cast<guint>(change->at), static_cast<guint>(change->count),
                            added.data(), static_cast<guint>(added.size()));
    }
    return replaced;
}

void RowList::updateSelection() {
    const auto place = contents->find(contents->getSelected());
    gtk_single_selection_set_can_unselect(selection.get(), true);
    gtk_single_selection_set_selected(selection.get(), place ? static_cast<guint>(*place) : GTK_INVALID_LIST_POSITION);
    gtk_single_selection_set_can_unselect(selection.get(), false);
}

bool RowList::keyPressed(guint key, GdkModifierType modifiers) {
    if ((modifiers & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SHIFT_MASK | GDK_SUPER_MASK)) != 0) {
        return false;
    }
    if (key == GDK_KEY_Escape) {
        spec.leave();
        return true;
    }
    const bool space = key == GDK_KEY_space || key == GDK_KEY_KP_Space;
    if (!space && key != GDK_KEY_Return && key != GDK_KEY_KP_Enter && key != GDK_KEY_ISO_Enter) {
        return false;
    }
    const ListRow* row = getFocusedRow();
    // A held key repeats itself: it runs a row once, and not the one which takes its place. A new press of the same
    // key on another row is told apart by the rows not having changed
    const gint64 now = g_get_monotonic_time();
    Held& last = held[key];
    const std::string id = row ? row->id : std::string();
    const bool repeated = now - last.at < G_TIME_SPAN_SECOND && (last.row == id || last.changes != changes);
    last = {now, id, changes};
    if (row && !repeated) {
        if (space && row->checked) {
            boxClicked(*row);
        } else {
            rowClicked(row->id);
        }
    }
    return true;
}

void RowList::rowClicked(const std::string& id) {
    if (const auto place = contents->find(id)) {
        contents->noteSelected(id);
        g_signal_handler_block(selection.get(), selectionHandler);
        updateSelection();
        g_signal_handler_unblock(selection.get(), selectionHandler);
        aliveFlag.post([run = spec.run, id]() { run(id); });
    }
}

void RowList::boxClicked(const ListRow& row) {
    aliveFlag.post([toggle = spec.toggle, id = row.id, on = !*row.checked]() { toggle(id, on); });
}

}  // namespace xoj::gui
