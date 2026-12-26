/*
 * Xournal++
 *
 * Submenu with the commands of the plugins
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <map>
#include <string>

#include <gio/gio.h>

#include "control/commands/CommandRegistry.h"  // for CommandListener
#include "util/Registration.h"

#include "AbstractSubmenu.h"

/// One submenu for each group of commands, that is for each plugin which has some
class PluginsSubmenu final: public Submenu, private CommandListener {
public:
    explicit PluginsSubmenu(CommandRegistry& commands);
    ~PluginsSubmenu() noexcept = default;

public:
    /// The registry greys out its commands
    void setDisabled(bool) override {}
    void addToMenubar(Menubar& menubar) override;

private:
    void commandAdded(const Command& command) override;
    void commandRemoved(const Command& command) override;
    void commandLabelChanged(const Command& command) override;
    void rebuildGroup(const CommandGroup& group);
    /// Where its submenu belongs
    int placeOfGroup(const std::string& id) const;

    CommandRegistry& commands;
    xoj::util::GObjectSPtr<GMenu> submenu;
    std::map<std::string, xoj::util::GObjectSPtr<GMenu>> groups;  ///< By CommandGroup::id
    xoj::util::Registration listening;
};
