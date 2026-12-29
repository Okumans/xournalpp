/*
 * Xournal++
 *
 * Forms: a dialog which asks for the values of a form
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <string>      // for string
#include <vector>      // for vector

#include <gtk/gtk.h>  // for GtkWindow

#include "util/Json.h"            // for Object
#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "Form.h"

class GladeSearchpath;

namespace xoj::form {

/// Exists as long as its window
class FormDialog final {
public:
    struct Question {
        std::string title;
        std::string description;
        std::string ok;  ///< On the button. "OK" if empty
        std::vector<FormField> fields;
        json::Object values;  ///< See Form
        /// Called once the window is closed
        std::function<void(json::Object, std::vector<PickedFile>)> answered;
        /// The user closed it, or cancel() was called. Neither of the two is called if the window is destroyed
        std::function<void()> cancelled;
    };

    /// @return the window, which comes up as soon as the program is back in the main loop
    static GtkWindow* open(GladeSearchpath* searchPath, GtkWindow* parent, Question question);

    /// Whether a window is open, or about to, which keeps the user from the others
    static bool isBusy();

    /// Closes the dialog of this window, which must be one of open()
    static void cancel(GtkWindow* window);
    /// Something which should go away with the dialog of this window
    static void keep(GtkWindow* window, std::shared_ptr<void> companion);

    FormDialog(const FormDialog&) = delete;
    FormDialog& operator=(const FormDialog&) = delete;

private:
    FormDialog(GladeSearchpath* searchPath, GtkWindow* parent, Question question);
    ~FormDialog() = default;
    static FormDialog* of(GtkWindow* window);
    void present();
    void accept();
    void onCancelled();
    /// Makes room for a message as far as the window goes: it grows only downwards
    void fitContent();

    GtkWindow* window;
    GtkWidget* okButton;
    GtkWidget* scrolled;
    int firstHeight = 0;  ///< Of the window, before there were messages
    Form form;
    std::function<void(json::Object, std::vector<PickedFile>)> answered;
    std::function<void()> cancelled;
    std::shared_ptr<void> companion;
    xoj::util::AliveFlag aliveFlag;
};

}  // namespace xoj::form
