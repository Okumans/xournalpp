/*
 * Xournal++
 *
 * The tabs of the sidebar which the program itself has
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <vector>  // for vector

#include "util/Registration.h"  // for Registration

class Control;
class SidebarTabs;

namespace xoj::sidebar {

// The ids of the tabs. Those of plugins begin with the name of the plugin and a dot
inline constexpr const char* CONTENTS_TAB = "contents";
inline constexpr const char* PAGES_TAB = "pages";
inline constexpr const char* LAYERS_TAB = "layers";
inline constexpr const char* LAYERSTACK_TAB = "layerstack";

/// They are there until the result is destroyed
[[nodiscard]] std::vector<xoj::util::Registration> addBuiltInTabs(SidebarTabs& tabs, Control& control);

}  // namespace xoj::sidebar
