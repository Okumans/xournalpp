/*
 * Xournal++
 *
 * Ctrl+? keyboard shortcut sheet, generated from the live accelerators and the bare-key table.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>

#include <gtk/gtk.h>

class ShortcutSheet {
public:
    ShortcutSheet(GtkWindow* window, GtkWidget* anchor, std::function<GMenuModel*()> model,
                  std::function<void()> onClosed);
    ~ShortcutSheet();

    ShortcutSheet(const ShortcutSheet&) = delete;
    ShortcutSheet& operator=(const ShortcutSheet&) = delete;

    void open();

private:
    void rebuild();
    void refilter();

    GtkWindow* window;
    std::function<GMenuModel*()> model;
    std::function<void()> onClosed;

    GtkWidget* popover = nullptr;
    GtkWidget* entry = nullptr;
    GtkWidget* scroller = nullptr;
    GtkWidget* flow = nullptr;
};
