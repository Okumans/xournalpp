/*
 * Xournal++
 *
 * Commands of the CommandRegistry as items of a menu
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gio/gio.h>  // for GMenu, GMenuItem

#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

struct Command;

namespace xoj::menu {

xoj::util::GObjectSPtr<GMenuItem> makeItem(const Command& command);

/// Makes the item of the command again, in the menu or in one of its sections and submenus. An open submenu stays open.
/// @return whether there was one
bool replaceItem(GMenu* menu, const Command& command);

}  // namespace xoj::menu
