#include "ContextMenuSection.h"

#include <algorithm>  // for find
#include <string>     // for string

#include "util/i18n.h"                 // for _
#include "util/raii/CStringWrapper.h"  // for OwnedCString

#include "CommandMenuItems.h"  // for makeItem, replaceItem

/// Property of GtkPopoverMenu: the label of a submenu, or "main"
static constexpr const char* VISIBLE_SUBMENU = "visible-submenu";

ContextMenuSection::ContextMenuSection(CommandRegistry& commands, CommandMenu place):
        commands(commands),
        place(place),
        section(g_menu_new(), xoj::util::adopt),
        submenu(g_menu_new(), xoj::util::adopt),
        listening(commands.listen(*this)) {
    rebuild();
}

void ContextMenuSection::insertInto(GtkPopoverMenu* popover, int position) {
    popovers.emplace_back(popover, xoj::util::ref);
    g_menu_insert_section(G_MENU(gtk_popover_menu_get_menu_model(popover)), position, nullptr,
                          G_MENU_MODEL(section.get()));
}

void ContextMenuSection::commandAdded(const Command& command) {
    if (command.spec.contextMenus.contains(place)) {
        rebuild();
    }
}
void ContextMenuSection::commandRemoved(const Command& command) { commandAdded(command); }
void ContextMenuSection::commandLabelChanged(const Command& command) {
    if (command.spec.contextMenus.contains(place)) {
        xoj::menu::replaceItem(section.get(), command);
    }
}

void ContextMenuSection::rebuild() {
    std::vector<const Command*> shown = commands.getCommands();
    std::erase_if(shown, [this](const Command* c) { return !c->spec.contextMenus.contains(place); });

    if (shown.size() > MAX_DIRECT) {
        fillSubmenu(shown);
        if (!inSubmenu) {
            g_menu_remove_all(section.get());
            g_menu_append_submenu(section.get(), _("Plugins"), G_MENU_MODEL(submenu.get()));
        }
        inSubmenu = true;
        return;
    }
    if (inSubmenu) {
        leaveSubmenu();
        inSubmenu = false;
    }
    g_menu_remove_all(section.get());
    for (const Command* command: shown) {
        g_menu_append_item(section.get(), xoj::menu::makeItem(*command).get());
    }
}

void ContextMenuSection::leaveSubmenu() {
    for (const auto& popover: popovers) {
        xoj::util::OwnedCString open;
        g_object_get(popover.get(), VISIBLE_SUBMENU, open.contentReplacer(), nullptr);
        if (g_strcmp0(open.get(), _("Plugins")) == 0) {
            g_object_set(popover.get(), VISIBLE_SUBMENU, "main", nullptr);
        }
    }
}

void ContextMenuSection::fillSubmenu(const std::vector<const Command*>& shown) {
    g_menu_remove_all(submenu.get());
    std::vector<std::string> done;
    for (const Command* first: shown) {
        const CommandGroup& group = first->spec.group;
        if (std::find(done.begin(), done.end(), group.id) != done.end()) {
            continue;
        }
        done.push_back(group.id);
        const xoj::util::GObjectSPtr<GMenu> items(g_menu_new(), xoj::util::adopt);
        for (const Command* command: shown) {
            if (command->spec.group.id == group.id) {
                g_menu_append_item(items.get(), xoj::menu::makeItem(*command).get());
            }
        }
        // The heading of a section is a text: "_" is not the mark of a mnemonic
        g_menu_append_section(submenu.get(), group.label.c_str(), G_MENU_MODEL(items.get()));
    }
}
