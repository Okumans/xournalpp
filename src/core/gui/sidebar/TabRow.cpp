#include "TabRow.h"

#include <algorithm>  // for find_if, max
#include <utility>    // for exchange, move

#include "gui/toolbarMenubar/ToolbarIcon.h"  // for newToolbarIcon
#include "util/GtkUtil.h"                    // for setAccessibleLabel
#include "util/Util.h"                       // for npos
#include "util/glib_casts.h"                 // for closure_notify_cb
#include "util/i18n.h"                       // for _

namespace xoj::sidebar {

namespace {
/// The icon theme draws its icons in colour, with more detail than the 16 px symbols of the other buttons
constexpr int TAB_ICON_SIZE = 20;
constexpr int SPACING = 2;
constexpr int MAX_MENU_HEIGHT = 420;
constexpr int MAX_NAME_CHARS = 30;
/// GtkCustomLayout passes on nothing but the widget
constexpr const char* THIS_ROW = "xoj-tab-row";

int naturalSize(GtkWidget* widget, GtkOrientation orientation) {
    int natural = 0;
    gtk_widget_measure(widget, orientation, -1, nullptr, &natural, nullptr, nullptr);
    return natural;
}

GtkWidget* makeIcon(const std::string& name) {
    GtkWidget* icon = xoj::toolbar::newToolbarIcon(name.c_str());
    gtk_image_set_pixel_size(GTK_IMAGE(icon), TAB_ICON_SIZE);
    return icon;
}
}  // namespace

std::vector<size_t> tabsWhichFit(const std::vector<int>& widths, int spacing, int menuWidth, int available,
                                 size_t open) {
    std::vector<size_t> shown;
    int used = 0;  // with the space behind each tab
    for (size_t i = 0; i < widths.size(); ++i) {
        shown.push_back(i);
        used += widths[i] + spacing;
    }
    if (used - spacing <= available) {
        return shown;
    }
    while (!shown.empty() && used + menuWidth > available) {
        // From the end, but not the open one
        const bool keepLast = shown.back() == open;
        if (keepLast && shown.size() == 1) {
            break;
        }
        const auto last = shown.end() - (keepLast ? 2 : 1);
        used -= widths[*last] + spacing;
        shown.erase(last);
    }
    return shown;
}

TabRow::TabRow(GtkBox* box, std::function<void(const std::string&)> choose): box(box), choose(std::move(choose)) {
    g_object_set_data(G_OBJECT(box), THIS_ROW, this);
    gtk_widget_set_layout_manager(GTK_WIDGET(box), gtk_custom_layout_new(nullptr, measure, allocate));
    makeMenu();
}

TabRow::~TabRow() {
    // The widgets go later, with the window
    g_object_set_data(G_OBJECT(box), THIS_ROW, nullptr);
    while (!tabs.empty()) {
        remove(tabs.back().id);
    }
    gtk_box_remove(box, menuButton);
}

void TabRow::makeMenu() {
    menuButton = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(menuButton), "pan-down-symbolic");
    gtk_widget_set_tooltip_text(menuButton, _("More panels"));
    xoj::util::gtk::setAccessibleLabel(menuButton, _("More panels"));

    menuList = GTK_LIST_BOX(gtk_list_box_new());
    gtk_list_box_set_selection_mode(menuList, GTK_SELECTION_NONE);
    gtk_widget_add_css_class(GTK_WIDGET(menuList), "navigation-sidebar");
    xoj::util::gtk::setAccessibleLabel(GTK_WIDGET(menuList), _("More panels"));
    g_signal_connect(menuList, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, gpointer d) {
                         auto* self = static_cast<TabRow*>(d);
                         const std::string id = self->listed.at(static_cast<size_t>(gtk_list_box_row_get_index(row)));
                         self->closeMenu();
                         self->toFocus = id;  // Its button comes into the row at the next allocation
                         self->choose(id);
                     }),
                     this);

    GtkWidget* scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroller), true);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), true);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroller), MAX_MENU_HEIGHT);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), GTK_WIDGET(menuList));

    menu = GTK_POPOVER(gtk_popover_new());
    gtk_widget_add_css_class(GTK_WIDGET(menu), "sidebar-tab-menu");
    gtk_popover_set_child(menu, scroller);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menuButton), GTK_WIDGET(menu));
    gtk_menu_button_set_create_popup_func(
            GTK_MENU_BUTTON(menuButton), +[](GtkMenuButton*, gpointer d) { static_cast<TabRow*>(d)->fillMenu(); }, this,
            nullptr);
    gtk_box_append(box, menuButton);
}

void TabRow::fillMenu() {
    while (GtkWidget* row = gtk_widget_get_first_child(GTK_WIDGET(menuList))) {
        gtk_list_box_remove(menuList, row);
    }
    listed = inMenu;
    for (const std::string& id: listed) {
        const Tab& tab = *findTab(id);
        GtkWidget* line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_box_append(GTK_BOX(line), makeIcon(tab.icon));
        GtkWidget* label = gtk_label_new(tab.name.c_str());
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(label), MAX_NAME_CHARS);
        gtk_box_append(GTK_BOX(line), label);
        GtkWidget* row = gtk_list_box_row_new();
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), line);
        xoj::util::gtk::setAccessibleLabel(row, tab.name.c_str());
        gtk_list_box_append(menuList, row);
    }
}

void TabRow::closeMenu() { gtk_popover_popdown(menu); }

void TabRow::insert(size_t index, std::string id, std::string name, std::string icon) {
    GtkWidget* button = gtk_toggle_button_new();
    gtk_button_set_child(GTK_BUTTON(button), makeIcon(icon));
    struct Click {
        TabRow* row;
        std::string id;
    };
    g_signal_connect_data(button, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                              const auto* click = static_cast<Click*>(d);
                              click->row->clicked(click->id);
                          }),
                          new Click{this, id}, xoj::util::closure_notify_cb<Click>, GConnectFlags(0));
    gtk_widget_set_tooltip_text(button, name.c_str());
    xoj::util::gtk::setAccessibleLabel(button, name.c_str());
    gtk_box_insert_child_after(box, button, index == 0 ? nullptr : tabs.at(index - 1).button);
    tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(index),
                {std::move(id), std::move(name), std::move(icon), button});
}

auto TabRow::findTab(std::string_view id) const -> const Tab* {
    const auto it = std::find_if(tabs.begin(), tabs.end(), [&](const Tab& t) { return t.id == id; });
    return it == tabs.end() ? nullptr : &*it;
}

GtkWidget* TabRow::getButton(std::string_view id) const {
    const Tab* tab = findTab(id);
    return tab ? tab->button : nullptr;
}

void TabRow::remove(std::string_view id) {
    const Tab* tab = findTab(id);
    if (!tab) {
        return;
    }
    GtkWidget* button = tab->button;
    std::erase(inMenu, tab->id);
    if (const auto line = std::find(listed.begin(), listed.end(), tab->id); line != listed.end()) {
        // Out of the open menu as well
        gtk_list_box_remove(
                menuList, GTK_WIDGET(gtk_list_box_get_row_at_index(menuList, static_cast<int>(line - listed.begin()))));
        listed.erase(line);
        if (listed.empty()) {
            closeMenu();
        }
    }
    tabs.erase(tabs.begin() + (tab - tabs.data()));
    gtk_box_remove(box, button);
}

void TabRow::setAvailable(std::string_view id, bool available) {
    gtk_widget_set_visible(findTab(id)->button, available);
}

void TabRow::setOpen(std::string_view id) {
    open = id;
    for (const Tab& tab: tabs) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(tab.button), tab.id == open);
    }
    // It may come out of the menu
    gtk_widget_queue_allocate(GTK_WIDGET(box));
}

void TabRow::clicked(const std::string& id) {
    if (id != open) {
        choose(id);
    } else {
        // The open one stays pressed in
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(getButton(id)), true);
    }
}

void TabRow::measure(GtkWidget* box, GtkOrientation orientation, int /*forSize*/, int* minimum, int* natural,
                     int* /*minimumBaseline*/, int* /*naturalBaseline*/) {
    const auto* self = static_cast<TabRow*>(g_object_get_data(G_OBJECT(box), THIS_ROW));
    if (!self) {
        return;
    }
    const int menuSize = naturalSize(self->menuButton, orientation);
    int all = 0;
    int largest = 0;
    int count = 0;
    for (const Tab& tab: self->tabs) {
        if (gtk_widget_get_visible(tab.button)) {
            const int size = naturalSize(tab.button, orientation);
            all += size + (count++ > 0 ? SPACING : 0);
            largest = std::max(largest, size);
        }
    }
    if (orientation == GTK_ORIENTATION_VERTICAL) {
        *minimum = *natural = std::max(largest, menuSize);
    } else {
        *minimum = std::min(all, largest + SPACING + menuSize);
        *natural = all;
    }
}

void TabRow::allocate(GtkWidget* box, int width, int height, int /*baseline*/) {
    if (auto* self = static_cast<TabRow*>(g_object_get_data(G_OBJECT(box), THIS_ROW))) {
        self->allocate(width, height);
    }
}

void TabRow::allocate(int width, int height) {
    std::vector<const Tab*> available;
    std::vector<int> widths;
    size_t openIndex = npos;
    for (const Tab& tab: tabs) {
        if (gtk_widget_get_visible(tab.button)) {
            if (tab.id == open) {
                openIndex = available.size();
            }
            available.push_back(&tab);
            widths.push_back(naturalSize(tab.button, GTK_ORIENTATION_HORIZONTAL));
        }
    }
    const int menuWidth = naturalSize(menuButton, GTK_ORIENTATION_HORIZONTAL);
    const std::vector<size_t> shown = tabsWhichFit(widths, SPACING, menuWidth, width, openIndex);

    const bool rightToLeft = gtk_widget_get_direction(GTK_WIDGET(box)) == GTK_TEXT_DIR_RTL;
    int x = 0;
    const auto place = [&](GtkWidget* button, int buttonWidth) {
        gtk_widget_set_child_visible(button, true);
        const GtkAllocation room{rightToLeft ? width - x - buttonWidth : x, 0, buttonWidth, height};
        gtk_widget_size_allocate(button, &room, -1);
        x += buttonWidth + SPACING;
    };
    std::vector<std::string> left;
    auto next = shown.begin();
    for (size_t i = 0; i < available.size(); ++i) {
        if (next != shown.end() && *next == i) {
            place(available[i]->button, widths[i]);
            ++next;
        } else {
            gtk_widget_set_child_visible(available[i]->button, false);
            left.push_back(available[i]->id);
        }
    }
    if (left.empty()) {
        gtk_widget_set_child_visible(menuButton, false);
    } else {
        place(menuButton, menuWidth);
    }

    const bool refreshMenu = left != inMenu && gtk_widget_get_visible(GTK_WIDGET(menu));
    inMenu = std::move(left);
    if ((refreshMenu || !toFocus.empty()) && !allocated) {
        // Before the next frame: the buttons fade for some time, and a slow computer is busy with nothing but drawing
        // then
        allocated = g_idle_add_full(
                G_PRIORITY_HIGH_IDLE,
                [](gpointer d) -> gboolean {
                    auto* self = static_cast<TabRow*>(d);
                    self->allocated.consume();
                    self->afterAllocation();
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
}

void TabRow::afterAllocation() {
    if (GtkWidget* button = getButton(std::exchange(toFocus, {}))) {
        gtk_widget_grab_focus(button);
    }
    if (gtk_widget_get_visible(GTK_WIDGET(menu)) && listed != inMenu) {
        fillMenu();
        if (inMenu.empty()) {
            closeMenu();
        }
    }
}

}  // namespace xoj::sidebar
