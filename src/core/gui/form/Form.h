/*
 * Xournal++
 *
 * Forms: a list of fields with their rows. Knows what the user changed, and what is wrong with it
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for shared_ptr, unique_ptr
#include <optional>
#include <string>  // for string
#include <vector>  // for vector

#include <adwaita.h>  // for AdwPreferencesGroup

#include "util/Json.h"              // for Object, Value
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "FieldRow.h"  // for PickedFile

namespace xoj::form {

class Field;

/// A field in a form
struct FormField {
    std::shared_ptr<const Field> field;
    /// What the user reads if the value is refused, or an empty text. `values` has those of all fields. May be empty
    std::function<std::string(const json::Value& value, const json::Object& values)> check{};
};

class Form final {
public:
    /// @param values by id, before the defaults. What is unknown or does not fit is passed over
    Form(std::vector<FormField> fields, const json::Object& values);
    ~Form();
    Form(const Form&) = delete;
    Form& operator=(const Form&) = delete;

    /// Once
    void addTo(AdwPreferencesGroup* group);

    struct Listener {
        std::function<void()> submitted;      ///< Enter in a text or a number
        std::function<void()> layoutChanged;  ///< A message came or went
    };
    void setListener(Listener newListener) { listener = std::move(newListener); }

    /// Of all fields, also of the refused ones, with what is typed and not finished
    json::Object getValues();

    /// Asks each field, shows what is wrong and goes to the first refused one. @return whether nothing is wrong
    bool validate();

    /// The files which are values because the user picked them here
    std::vector<PickedFile> getPicked() const;

    void focusFirst();

    struct Change {
        const Field& field;
        json::Value value;
        std::string refusal;
        std::optional<PickedFile> picked;
    };
    /// What the user changed and is not taken yet
    std::vector<Change> takeChanges();
    /// Shows a value which was stored meanwhile, unless the user changed this field
    void showStored(const std::string& id, const json::Value* stored);

private:
    struct Item;
    void onChanged(Item& item);
    void onLeft(Item& item);
    std::string refusalOf(const Item& item, const json::Object& values) const;
    void showMessage(Item& item, const std::string& text, bool announce);
    static void scrollToMessage(Item& item);
    json::Object collect() const;

    std::vector<std::unique_ptr<Item>> items;
    Listener listener;
};

/// Texts of others are no markup
void setGroupTexts(AdwPreferencesGroup* group, const std::string& title, const std::string& description);

}  // namespace xoj::form
