/*
 * Xournal++
 *
 * Forms: one field on the screen with its message, and the rule when it is asked
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <string>      // for string
#include <utility>     // for exchange, move

#include <gtk/gtk.h>  // for GtkWidget

#include "util/Json.h"              // for Object
#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "Form.h"  // for FormField

namespace xoj::form {

class FieldRow;

/**
 * What a field remembers about the user. Whoever makes the item keeps it, so that it is there also while the field
 * has no widgets. It is changed by what happens only
 */
class FieldMemory {
public:
    bool isTouched() const { return touched; }
    bool isStrict() const { return strict; }
    /// What is shown below the field. Empty: nothing is wrong
    const std::string& getMessage() const { return message.empty() ? unstored : message; }

    /// The user has given the field a value
    void typed() {
        touched = true;
        unstored.clear();
    }
    /// What the user gave is shown but was not stored, and no check says so. Empty: nothing of that kind
    void notStored(std::string why) { unstored = std::move(why); }
    /// The value of the user is taken over by whoever asks. @return whether there was one
    bool takeTouched() { return std::exchange(touched, false); }
    /// A check has decided. @param keeps whether the field is asked again with each change from now on
    void checked(std::string text, bool keeps) {
        message = std::move(text);
        strict = strict || keeps;
    }
    /// The value comes from elsewhere: nothing of the user is in it
    void reset() { *this = {}; }

private:
    bool touched = false;  ///< by the user
    bool strict = false;   ///< It was refused once: asked again with each change
    std::string message;
    std::string unstored;  ///< See notStored()
};

class FormItem final {
public:
    struct Listener {
        std::function<void()> changed;        ///< The value is another one. Others may be refused by that now
        std::function<void()> submitted;      ///< Enter in a text or a number
        std::function<void()> layoutChanged;  ///< A message came or went
        std::function<bool()> takesEnter{};   ///< Of a text of several lines, see FieldRow::Listener
        std::function<void()> left{};         ///< The keyboard went to something else
    };

    /**
     * @param memory lives longer than the item. A message which is in it is shown
     * @param values those of all fields, by id, for `check`
     */
    FormItem(FormField spec, std::unique_ptr<FieldRow> row, FieldMemory& memory, std::function<json::Object()> values,
             Listener listener);
    ~FormItem();
    FormItem(const FormItem&) = delete;
    FormItem& operator=(const FormItem&) = delete;

    const FormField& getSpec() const { return spec; }
    /// The same field with other words or another `check`: the widgets stay
    void setSpec(FormField newSpec) { spec = std::move(newSpec); }
    FieldRow& getRow() const { return *row; }
    /// The label with the message, which the owner puts below the field
    GtkWidget* getMessage() const { return message.get(); }
    /// What is shown and hidden in place of the label, if that stands in something
    void setMessageHolder(GtkWidget* widget);

    /// Why this value is refused, or an empty text
    std::string refusal(const json::Object& values) const;
    /// Asks again if it was refused once
    void recheck(const json::Object& values);
    /// Asks and shows what is wrong. @return whether nothing is
    bool validate(const json::Object& values);
    /// Gives the field the keyboard, shows its message and says it
    void goTo();
    /// Shows what the memory has: it may have been changed by others
    void showMemory() { present(memory.getMessage(), false); }
    /// No question which waits for the user to be away
    void cancelCheck() { pendingCheck.cancel(); }

private:
    void userChanged();
    void left();
    void show(const std::string& text, bool announce);
    void present(const std::string& text, bool announce);
    void scrollToMessage();

    FormField spec;
    std::unique_ptr<FieldRow> row;
    FieldMemory& memory;
    std::function<json::Object()> values;
    Listener listener;
    xoj::util::WidgetSPtr message;
    GtkWidget* holder;  ///< What is shown and hidden
    xoj::util::GSourceURef pendingCheck;
};

}  // namespace xoj::form
