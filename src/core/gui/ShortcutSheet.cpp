#include "ShortcutSheet.h"

#include <algorithm>

#include <map>
#include <string>
#include <vector>

#include <glib/gi18n.h>

#include "gui/menus/MenuIndex.h"

#include "gui/inputdevices/BareKeyShortcuts.h"

namespace {
constexpr const char* SEARCH_KEY = "xopp-shortcut-search";

struct Row {
    std::vector<std::string> keys;
    std::string description;
};

struct Group {
    std::string title;
    std::vector<Row> rows;
};

auto splitKeyLabel(const std::string& label) -> std::vector<std::string> {
    // Bare-key labels are short and literal ("P", "1–0", "[ ]"); keep them as a single cap.
    return {label};
}

auto buildGroup(const Group& g) -> GtkWidget* {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_bottom(box, 18);

    GtkWidget* title = gtk_label_new(g.title.c_str());
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_widget_add_css_class(title, "heading");
    gtk_widget_set_margin_bottom(title, 2);
    gtk_box_append(GTK_BOX(box), title);

    GtkWidget* grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    int r = 0;
    for (const auto& row: g.rows) {
        GtkWidget* caps = xoj::menu::makeKeyCaps(row.keys);
        gtk_widget_set_halign(caps, GTK_ALIGN_START);
        // A fixed key column keeps descriptions aligned across groups without letting one long combo widen it.
        gtk_widget_set_size_request(caps, 112, -1);
        GtkWidget* desc = gtk_label_new(row.description.c_str());
        gtk_label_set_xalign(GTK_LABEL(desc), 0);
        gtk_label_set_wrap(GTK_LABEL(desc), true);
        gtk_label_set_max_width_chars(GTK_LABEL(desc), 28);
        gtk_grid_attach(GTK_GRID(grid), caps, 0, r, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), desc, 1, r, 1, 1);

        std::string search = row.description;
        for (const auto& k: row.keys) {
            search += " " + k;
        }
        search += " " + g.title;
        for (GtkWidget* w: {caps, desc}) {
            g_object_set_data_full(G_OBJECT(w), SEARCH_KEY, g_strdup(search.c_str()), g_free);
        }
        ++r;
    }
    gtk_box_append(GTK_BOX(box), grid);
    return box;
}
}  // namespace

ShortcutSheet::ShortcutSheet(GtkWindow* window, GtkWidget* anchor, std::function<GMenuModel*()> model,
                             std::function<void()> onClosed):
        window(window), model(std::move(model)), onClosed(std::move(onClosed)) {
    popover = gtk_popover_new();
    gtk_widget_add_css_class(popover, "shortcut-sheet");
    gtk_popover_set_has_arrow(GTK_POPOVER(popover), false);
    gtk_popover_set_position(GTK_POPOVER(popover), GTK_POS_BOTTOM);
    gtk_widget_set_parent(popover, anchor);

    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    entry = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(entry), _("Search shortcuts"));
    gtk_widget_set_margin_start(entry, 12);
    gtk_widget_set_margin_end(entry, 12);
    gtk_widget_set_margin_top(entry, 12);
    gtk_widget_set_margin_bottom(entry, 12);
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_PROPERTY_LABEL, _("Search shortcuts"), -1);
    gtk_box_append(GTK_BOX(box), entry);

    flow = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
    gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), false);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(flow), 1);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 3);
    gtk_widget_set_valign(flow, GTK_ALIGN_START);

    scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    // A permanent scrollbar is the cue that more groups follow below the fold.
    gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(scroller), false);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), true);
    // Width and height are fitted to the window on every open() (one column in narrow windows).
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), flow);
    gtk_box_append(GTK_BOX(box), scroller);

    gtk_popover_set_child(GTK_POPOVER(popover), box);

    g_signal_connect(entry, "search-changed",
                     G_CALLBACK(+[](GtkSearchEntry*, gpointer self) { static_cast<ShortcutSheet*>(self)->refilter(); }),
                     this);
    g_signal_connect(entry, "stop-search", G_CALLBACK(+[](GtkSearchEntry*, gpointer self) {
                         gtk_popover_popdown(GTK_POPOVER(static_cast<ShortcutSheet*>(self)->popover));
                     }),
                     this);
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkPopover*, gpointer self) {
                         auto* s = static_cast<ShortcutSheet*>(self);
                         if (s->onClosed) {
                             s->onClosed();
                         }
                     }),
                     this);
}

ShortcutSheet::~ShortcutSheet() {
    if (popover) {
        gtk_widget_unparent(popover);
    }
}

void ShortcutSheet::open() {
    rebuild();
    // Fit the window: a popover larger than the window cannot be shown on some backends (e.g. an 800px display).
    const int winW = gtk_widget_get_width(GTK_WIDGET(window));
    const int winH = gtk_widget_get_height(GTK_WIDGET(window));
    const int width = std::clamp(winW - 48, 280, 860);
    const int height = std::clamp(winH - 180, 160, 540);
    gtk_widget_set_size_request(scroller, width, -1);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroller), height);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), width < 600 ? 1 : 3);
    gtk_editable_set_text(GTK_EDITABLE(entry), "");
    gtk_popover_popup(GTK_POPOVER(popover));
    gtk_widget_grab_focus(entry);
}

void ShortcutSheet::rebuild() {
    while (GtkWidget* child = gtk_widget_get_first_child(flow)) {
        gtk_flow_box_remove(GTK_FLOW_BOX(flow), child);
    }

    std::vector<Group> groups;
    // Groups with the same title (bare-key "Tools" and the "Tools" menu) share one heading.
    std::map<std::string, size_t> byTitle;
    auto groupFor = [&](const std::string& title) -> Group& {
        auto it = byTitle.find(title);
        if (it == byTitle.end()) {
            it = byTitle.emplace(title, groups.size()).first;
            groups.push_back({title, {}});
        }
        return groups[it->second];
    };

    std::vector<Row> windowExtras;  // bare keys about the window itself join the Window group
    for (const auto& b: xoj::keys::bareKeyBindings()) {
        std::string g = b.group ? b.group : _("Keys");
        if (g == "Help" || g == _("Help")) {
            windowExtras.push_back({splitKeyLabel(b.keyLabel), b.description});
            continue;
        }
        groupFor(g).rows.push_back({splitKeyLabel(b.keyLabel), b.description});
    }

    GtkApplication* app = gtk_window_get_application(window);
    {
        // Labels come from the accelerators actually registered on the application.
        Group& winGroup = groupFor(_("Window"));
        auto addAccelRow = [&](const char* action, const char* description) {
            if (auto keys = xoj::menu::acceleratorKeys(app, action); !keys.empty()) {
                winGroup.rows.push_back({std::move(keys), description});
            }
        };
        addAccelRow("win.command-palette", _("Command palette"));
        addAccelRow("win.show-shortcuts", _("Keyboard shortcuts"));
        for (auto& r: windowExtras) {
            if (r.keys == std::vector<std::string>{"?"}) {
                r.description = _("Keyboard shortcuts (outside text)");
            }
            winGroup.rows.push_back(std::move(r));
        }
        addAccelRow("win.main-menu", _("Main menu"));
        winGroup.rows.push_back({{"Esc"}, _("Close popover or finish editing")});
    }

    // One group per top-level menu, holding the commands that have an accelerator.
    for (const auto& cmd: xoj::menu::collectMenuCommands(model ? model() : nullptr)) {
        if (cmd.action == "win.command-palette" || cmd.action == "win.show-shortcuts") {
            continue;
        }
        auto keys = xoj::menu::acceleratorKeys(app, cmd.detailedAction);
        if (keys.empty()) {
            continue;
        }
        std::string top = cmd.path.substr(0, cmd.path.find(" › "));
        if (top.empty()) {
            top = _("Other");
        }
        groupFor(top).rows.push_back({std::move(keys), cmd.label});
    }

    for (const auto& g: groups) {
        if (!g.rows.empty()) {
            gtk_flow_box_append(GTK_FLOW_BOX(flow), buildGroup(g));
        }
    }
}

void ShortcutSheet::refilter() {
    std::string q = gtk_editable_get_text(GTK_EDITABLE(entry));
    for (GtkWidget* child = gtk_widget_get_first_child(flow); child; child = gtk_widget_get_next_sibling(child)) {
        GtkWidget* groupBox = gtk_flow_box_child_get_child(GTK_FLOW_BOX_CHILD(child));
        GtkWidget* grid = gtk_widget_get_last_child(groupBox);
        bool any = false;
        for (GtkWidget* w = gtk_widget_get_first_child(grid); w; w = gtk_widget_get_next_sibling(w)) {
            const char* text = static_cast<const char*>(g_object_get_data(G_OBJECT(w), SEARCH_KEY));
            bool match = q.empty() || (text && xoj::menu::fuzzyScore(q, text) >= 0);
            gtk_widget_set_visible(w, match);
            any |= match;
        }
        gtk_widget_set_visible(child, any);
    }
}
