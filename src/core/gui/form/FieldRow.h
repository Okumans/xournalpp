/*
 * Xournal++
 *
 * Forms: the row of a field on the screen
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <optional>    // for optional
#include <string>      // for string
#include <vector>      // for vector

#include <gtk/gtk.h>  // for GtkWidget

#include "util/Json.h"              // for Value
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

namespace xoj::form {

class Field;

struct PickedFile;

class FieldRow {
public:
    virtual ~FieldRow();
    FieldRow(const FieldRow&) = delete;
    FieldRow& operator=(const FieldRow&) = delete;

    struct Listener {
        std::function<void()> changed;    ///< by the user
        std::function<void()> left;       ///< The keyboard went to something else
        std::function<void()> activated;  ///< Enter was pressed where it means "done"
        /// For a text of several lines: whether Enter means "done" now. Else it is a new line
        std::function<bool()> takesEnter{};
    };
    void setListener(Listener newListener) { listener = std::move(newListener); }

    GtkWidget* getWidget() const { return row.get(); }
    /// The widget which has the keyboard while the field is used
    GtkWidget* getControl() const { return control ? control.get() : row.get(); }

    /// In a panel: whether it is small enough to stand beside its name
    virtual bool standsBeside() const { return false; }
    /// Before the row goes to another place, which takes the keyboard away from the widget `of` inside of it
    /// @return what gives it back afterwards, if it can, with what the user had there
    virtual std::function<bool()> keepKeyboard(GtkWidget* of) {
        return [of]() -> bool { return gtk_widget_grab_focus(of); };
    }

    /// What was shown last, until the user changes it
    const json::Value& getValue() const { return value; }
    /// Tells nobody. The value is one which the field accepts
    void show(json::Value newValue);
    /// Set only if the value is there because the user picked it, not because it was stored or a default
    virtual const PickedFile* getPicked() const { return nullptr; }
    /// Takes over what is typed and not finished
    virtual void commit() {}
    /// What is typed and not finished, taken out of the row so that it does not become the value
    virtual std::optional<std::string> takeUnfinished() { return std::nullopt; }
    /// Puts it into the row which takes its place
    virtual void resume(const std::string& unfinished) {}
    /// Whether the user is at something which ends if the row leaves its box: composed text of an input method, or a
    /// window or list which the row has opened
    virtual bool isBusy() const { return composing; }
    /// The same field with other words: those which the row keeps for itself
    virtual void adopt(const Field&) {}
    /// What a screen reader says beside the name, together with what the row says of its value
    void describeControl(const std::string& about);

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
    void changesWith(gpointer widget, const char* signal);
    void onChanged();
    void refuse(std::string why);
    /// For a control which a screen reader cannot read the value of
    void sayValue(const std::string& text);
    /// Whether the value is put into the widgets, so that what they tell is not the user
    bool isShowing() const { return showing; }
    /// Notes whether this GtkText or GtkTextView has composed text of an input method
    void watchComposing(GtkWidget* text);
    /// For what this object listens to: its signals end with this object, also if somebody else still holds it
    void watch(gpointer object);

    /// The widget which has the keyboard while the field is used, if it is not the row
    void setControl(GtkWidget* widget, const std::string& name);
    /// For a row in which text is typed: Enter finishes the form
    void useTextOf(GtkWidget* editable);

    /// For keepKeyboard() of a text in one line: it takes the keyboard anew with its cursor and its marked text
    static std::function<bool()> keepCursor(GtkWidget* text);
    /// A screen reader reads this as the name of the control
    void nameControl(const std::string& name);
    Listener& getListener() { return listener; }

    xoj::util::GObjectSPtr<GtkWidget> row;

private:
    json::Value value;
    std::string ownRefusal;
    Listener listener;
    bool showing = false;
    bool composing = false;
    std::string about;      ///< The description
    std::string saidValue;  ///< See sayValue()
    void updateDescription();
    xoj::util::GObjectSPtr<GtkWidget> control;
    std::vector<xoj::util::GObjectSPtr<GObject>> watched;
};

}  // namespace xoj::form
