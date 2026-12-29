/*
 * Xournal++
 *
 * The commands of plugins in the context menu of a page or a layer
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <vector>   // for vector

#include <gtk/gtk.h>  // for GMenu, GtkPopoverMenu

#include "control/commands/CommandRegistry.h"  // for CommandListener, CommandMenu
#include "util/Registration.h"                 // for Registration
#include "util/raii/GObjectSPtr.h"             // for GObjectSPtr

/// One section, which several menus can show. While there are no commands for it, nothing of it is on screen
class ContextMenuSection final: private CommandListener {
public:
    /// So many commands stand in the menu itself. If there are more, all of them go into a submenu. 0: always
    static constexpr size_t MAX_DIRECT = 5;

    ContextMenuSection(CommandRegistry& commands, CommandMenu place);
    ~ContextMenuSection() = default;

    /// @param popover shows a GMenu, which gets the section
    /// @param position the number of items before it, or -1 for the end of the menu
    void insertInto(GtkPopoverMenu* popover, int position);

private:
    void commandAdded(const Command& command) override;
    void commandRemoved(const Command& command) override;
    void commandLabelChanged(const Command& command) override;

    void rebuild();
    /// GTK shows an empty menu when the submenu which is open goes away
    void leaveSubmenu();
    void fillSubmenu(const std::vector<const Command*>& shown);

    CommandRegistry& commands;
    const CommandMenu place;
    xoj::util::GObjectSPtr<GMenu> section;
    /// It is filled again and never made again: so it can stay open meanwhile
    xoj::util::GObjectSPtr<GMenu> submenu;
    bool inSubmenu = false;
    std::vector<xoj::util::GObjectSPtr<GtkPopoverMenu>> popovers;
    xoj::util::Registration listening;
};
