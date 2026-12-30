/*
 * Xournal++
 *
 * Tests: what the style bar does by itself or by the pointer
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gtk/gtk.h>

#include "gui/stylebar/StyleBar.h"

namespace xoj::stylebar {
struct StyleBarTestPeer {
    static void add(StyleBar& bar, StyleGroup group) { bar.addGroup(group); }
    static void remove(StyleBar& bar, StyleGroup group) {
        bar.removeGroup(group);
        bar.removeEnded();  // As the next refresh
    }
    /// The pointer goes down on a slider, or up
    static void hold(StyleBar& bar, GtkRange* slider, bool down) { bar.holdSlider(slider, down); }
};
}  // namespace xoj::stylebar
