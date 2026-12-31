/*
 * Xournal++
 *
 * The keys of buttons: they press them while the keyboard is in a panel
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <string>      // for string

#include <gtk/gtk.h>  // for GtkWidget

#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

namespace xoj::blocks {

/**
 * Hears the keys of the window before the accelerators of the app do, as long as the keyboard is in `area` and not in
 * a text. Space stays with what presses itself with it, such as another button or a row of a list.
 */
class ButtonKeys final {
public:
    /**
     * @param find the key of the block whose button has this shortcut, a keyval of ASCII or GDK_KEY_space, or an empty
     * text
     * @param press presses it. Not called for a key which repeats itself
     */
    ButtonKeys(GtkWidget* area, std::function<std::string(guint)> find, std::function<void(const std::string&)> press);
    ~ButtonKeys();
    ButtonKeys(const ButtonKeys&) = delete;
    ButtonKeys& operator=(const ButtonKeys&) = delete;

private:
    void attach();
    void detach();
    bool keyPressed(guint key, guint keycode, GdkModifierType state);

    GtkWidget* area;  ///< Outlives this
    std::function<std::string(guint)> find;
    std::function<void(const std::string&)> press;
    xoj::util::GObjectSPtr<GtkEventController> controller;  ///< On the window, or nullptr
};

}  // namespace xoj::blocks
