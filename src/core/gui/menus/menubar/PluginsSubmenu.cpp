#include "PluginsSubmenu.h"

#include <set>
#include <string_view>
#include <vector>

#include "gui/menus/MenuIndex.h"
#include "util/Assert.h"
#include "util/i18n.h"
#include "util/raii/GVariantSPtr.h"

#include "Menubar.h"

/// position of the plugin submenu, from the end of the menu bar: 1 means just before the last one (About)
static constexpr int POSITION_IN_MENUBAR_FROM_END = 1;

namespace {
using MenuSPtr = xoj::util::GObjectSPtr<GMenu>;
using MenuItemSPtr = xoj::util::GObjectSPtr<GMenuItem>;

/// "//File///New/" -> {"File", "New"}
std::vector<std::string> splitPath(std::string_view path) {
    std::vector<std::string> segments;
    while (!path.empty()) {
        const size_t end = path.find('/');
        if (end != 0) {
            segments.emplace_back(path.substr(0, end));
        }
        path.remove_prefix(end == std::string_view::npos ? path.size() : end + 1);
    }
    return segments;
}

/// The submenus of a group, made when the first command needs them
class SubmenuTree {
public:
    explicit SubmenuTree(GMenu* root) { menus.emplace("", root); }

    GMenu* get(const std::vector<std::string>& segments) {
        std::string path;
        GMenu* menu = menus.at(path);
        for (const std::string& segment: segments) {
            path += '/' + segment;
            auto& child = menus[path];
            if (!child) {
                MenuSPtr made(g_menu_new(), xoj::util::adopt);
                g_menu_append_submenu(menu, segment.c_str(), G_MENU_MODEL(made.get()));
                child = made.get();  // Its parent owns it
            }
            menu = child;
        }
        return menu;
    }

private:
    std::map<std::string, GMenu*> menus;
};

MenuItemSPtr makeItem(const Command& command) {
    const CommandSpec& spec = command.spec;
    const std::string label = spec.labelHasMnemonic ? spec.label : xoj::menu::escapeMnemonic(spec.label);
    MenuItemSPtr item(g_menu_item_new(label.c_str(), command.action.c_str()), xoj::util::adopt);
    if (!spec.canvasKey.empty()) {
        g_menu_item_set_attribute(item.get(), xoj::menu::CANVAS_KEY_ATTRIBUTE, "s", spec.canvasKey.c_str());
    }
    return item;
}

/// Changes an item without closing the submenus around it
bool replaceItem(GMenu* menu, const Command& command) {
    GMenuModel* model = G_MENU_MODEL(menu);
    for (int i = 0; i < g_menu_model_get_n_items(model); ++i) {
        xoj::util::GObjectSPtr<GMenuModel> child(g_menu_model_get_item_link(model, i, G_MENU_LINK_SUBMENU),
                                                 xoj::util::adopt);
        if (child) {
            if (replaceItem(G_MENU(child.get()), command)) {
                return true;
            }
            continue;
        }
        xoj::util::GVariantSPtr action(
                g_menu_model_get_item_attribute_value(model, i, G_MENU_ATTRIBUTE_ACTION, G_VARIANT_TYPE_STRING),
                xoj::util::adopt);
        if (action && command.action == g_variant_get_string(action.get(), nullptr)) {
            g_menu_remove(menu, i);
            g_menu_insert_item(menu, i, makeItem(command).get());
            return true;
        }
    }
    return false;
}
}  // namespace

PluginsSubmenu::PluginsSubmenu(CommandRegistry& commands):
        commands(commands), submenu(g_menu_new(), xoj::util::adopt), listening(commands.listen(*this)) {
    MenuSPtr firstSection(g_menu_new(), xoj::util::adopt);
    g_menu_append(firstSection.get(), _("Plugin Manager"), "win.plugin-manager");

    g_menu_append_section(submenu.get(), nullptr, G_MENU_MODEL(firstSection.get()));

    for (const Command* command: commands.getCommands()) {
        if (!groups.contains(command->spec.group.id)) {
            rebuildGroup(command->spec.group);
        }
    }
}

void PluginsSubmenu::rebuildGroup(const CommandGroup& group) {
    auto& menu = groups[group.id];
    if (!menu) {
        menu.reset(g_menu_new(), xoj::util::adopt);
        const std::string label = xoj::menu::escapeMnemonic(group.label);
        g_menu_insert_submenu(submenu.get(), placeOfGroup(group.id), label.c_str(), G_MENU_MODEL(menu.get()));
    }
    g_menu_remove_all(menu.get());
    SubmenuTree tree(menu.get());
    for (const Command* command: commands.getCommands()) {
        if (command->spec.group.id == group.id) {
            g_menu_append_item(tree.get(splitPath(command->spec.menuPath)), makeItem(*command).get());
        }
    }
    if (g_menu_model_get_n_items(G_MENU_MODEL(menu.get())) > 0) {
        return;
    }
    GMenuModel* all = G_MENU_MODEL(submenu.get());
    for (int i = 0; i < g_menu_model_get_n_items(all); ++i) {
        xoj::util::GObjectSPtr<GMenuModel> child(g_menu_model_get_item_link(all, i, G_MENU_LINK_SUBMENU),
                                                 xoj::util::adopt);
        if (child.get() == G_MENU_MODEL(menu.get())) {
            g_menu_remove(submenu.get(), i);
            break;
        }
    }
    groups.erase(group.id);
}

int PluginsSubmenu::placeOfGroup(const std::string& id) const {
    // In the order of their first commands, after the section with the plugin manager
    int place = 1;
    std::set<std::string> before;
    for (const Command* command: commands.getCommands()) {
        if (command->spec.group.id == id) {
            break;
        }
        if (groups.contains(command->spec.group.id) && before.insert(command->spec.group.id).second) {
            ++place;
        }
    }
    return place;
}

void PluginsSubmenu::commandAdded(const Command& command) { rebuildGroup(command.spec.group); }
void PluginsSubmenu::commandRemoved(const Command& command) { rebuildGroup(command.spec.group); }
void PluginsSubmenu::commandLabelChanged(const Command& command) {
    replaceItem(groups.at(command.spec.group.id).get(), command);
}

void PluginsSubmenu::addToMenubar(Menubar& menubar) {
    GMenuModel* mainmenu = menubar.getModel();
    int insertionPlace = g_menu_model_get_n_items(mainmenu) - POSITION_IN_MENUBAR_FROM_END;
    xoj_assert(insertionPlace >= 0);
    g_menu_insert_submenu(G_MENU(mainmenu), insertionPlace, _("Plugin"), G_MENU_MODEL(submenu.get()));
}
