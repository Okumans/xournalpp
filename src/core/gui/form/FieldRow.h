/*
 * Xournal++
 *
 * Forms: the row of a field on the screen
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <string>      // for string
#include <vector>      // for vector

#include <gtk/gtk.h>  // for GtkWidget

#include "util/Json.h"              // for Value
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

#include "filesystem.h"  // for path

namespace xoj::form {

class Field;

/// A file which the user chose for reading in the window for it
struct PickedFile {
    std::string path;  ///< The value of the field
    fs::path real;     ///< What it was when it was chosen, without links
};

class FieldRow {
public:
    virtual ~FieldRow();
    FieldRow(const FieldRow&) = delete;
    FieldRow& operator=(const FieldRow&) = delete;

    struct Listener {
        std::function<void()> changed;    ///< by the user
        std::function<void()> left;       ///< The keyboard went to something else
        std::function<void()> activated;  ///< Enter was pressed where it means "done"
    };
    void setListener(Listener newListener) { listener = std::move(newListener); }

    GtkWidget* getWidget() const { return row.get(); }

    /// What was shown last, until the user changes it
    const json::Value& getValue() const { return value; }
    /// Tells nobody. The value is one which the field accepts
    void show(json::Value newValue);
    /// Set only if the value is there because the user picked it, not because it was stored or a default
    virtual const PickedFile* getPicked() const { return nullptr; }
    /// Takes over what is typed and not finished
    virtual void commit() {}

    /// Why the row did not take what the user chose. Empty again with the next change
    const std::string& getOwnRefusal() const { return ownRefusal; }

    void focus() { gtk_widget_grab_focus(getControl()); }
    /// @param message the widget with the text about it, or nullptr: nothing is wrong
    void markRefused(GtkWidget* message);

protected:
    explicit FieldRow(GtkWidget* row);
    /// Sets title and description. For a row whose kind has no second line, the description is behind a button
    void describe(const Field& field);

    virtual void display(const json::Value& value) = 0;
    /// The value which the widgets have now
    virtual json::Value read() const = 0;

    /// Connects a signal without other arguments than a GParamSpec
    void changesWith(GtkWidget* widget, const char* signal);
    void onChanged();
    void refuse(std::string why);
    /// For what this object listens to: its signals end with this object, also if somebody else still holds it
    void watch(gpointer object);

    /// The widget which has the keyboard while the field is used, if it is not the row
    void setControl(GtkWidget* widget, const std::string& name);
    /// For a row in which text is typed: Enter finishes the form
    void useTextOf(GtkWidget* editable);
    GtkWidget* getControl() const { return control ? control.get() : row.get(); }

    xoj::util::GObjectSPtr<GtkWidget> row;

private:
    json::Value value;
    std::string ownRefusal;
    Listener listener;
    bool showing = false;
    xoj::util::GObjectSPtr<GtkWidget> control;
    std::vector<xoj::util::GObjectSPtr<GObject>> watched;
};

}  // namespace xoj::form
