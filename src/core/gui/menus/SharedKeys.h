/*
 * Xournal++
 *
 * Which keys of added commands something else uses too
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>
#include <vector>

#include <gtk/gtk.h>

class CommandRegistry;

namespace xoj::menu {

/// One sentence for each key of the commands of this group (see CommandGroup::id) which has another user
/// @param model the main menu, which knows the names of the built-in actions
std::vector<std::string> describeSharedKeys(const CommandRegistry& commands, const std::string& group,
                                            GtkApplication* app, GMenuModel* model);

}  // namespace xoj::menu
