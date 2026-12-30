/*
 * Xournal++
 *
 * Forms: a field which the user fills in, described as data
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>       // for shared_ptr, unique_ptr
#include <optional>     // for optional
#include <span>         // for span
#include <stdexcept>    // for runtime_error
#include <string>       // for string
#include <string_view>  // for string_view

#include "util/Json.h"  // for Value, Object

#include "filesystem.h"  // for path

namespace xoj::form {

class BarControl;
class BarHost;
class FieldRow;

/// A file which the user chose for reading in the window for it
struct PickedFile {
    std::string path;  ///< The value of the field
    fs::path real;     ///< What it was when it was chosen, without links
};

/// The description of a form is wrong. The text is for its author, not for the user
class FormError: public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// The member of this name, or nullptr
const json::Value* find(const json::Object& object, std::string_view name);
/// Adds it, or gives it another value
void put(json::Object& object, std::string_view name, json::Value value);
bool isSame(const json::Value& a, const json::Value& b);
/// Whole numbers become integers
json::Value numberValue(double number);

/// What the author wrote for a field. Each option is taken once: what is left over does not exist
class FieldOptions {
public:
    explicit FieldOptions(json::Object options): options(std::move(options)) {}

    std::optional<json::Value> take(std::string_view name);
    /// Empty if there is none. @throw FormError if it is no text
    std::string takeText(std::string_view name);
    std::optional<double> takeNumber(std::string_view name);
    bool takeBool(std::string_view name, bool fallback);

    const json::Object& rest() const { return options; }

private:
    json::Object options;
};

/**
 * A field with its options. Each kind ("text", "number" ...) is a class of its own, see fieldKinds(). A value is what
 * is stored for it, as JSON.
 */
class Field {
public:
    virtual ~Field() = default;
    Field(const Field&) = delete;
    Field& operator=(const Field&) = delete;

    const std::string& getId() const { return id; }
    const std::string& getLabel() const { return label; }
    /// For places with little room
    const std::string& getShortLabel() const { return shortLabel.empty() ? label : shortLabel; }
    const std::string& getDescription() const { return description; }
    const json::Value& getDefault() const { return defaultValue; }
    /// The name of its kind, as in fieldKinds()
    const std::string& getKindName() const { return kind; }

    /// The value as it is kept, or nothing if it is none of this field
    virtual std::optional<json::Value> accept(const json::Value& value) const = 0;
    /// As accept(), for what was stored under other options: something close to it if that makes sense
    virtual std::optional<json::Value> repair(const json::Value& value) const { return accept(value); }
    /// `stored` if there is one and it can be used, else the default
    json::Value effective(const json::Value* stored) const;
    /// Which values it has, for the author: "a number from 1 to 5"
    virtual std::string describeValues() const = 0;
    /// Why the user cannot leave this value there, or an empty text
    virtual std::string refusal(const json::Value&) const { return {}; }

    /// Whether the value is a file which the user picks to be read
    virtual bool isFileToRead() const { return false; }

    virtual std::unique_ptr<FieldRow> makeRow() const = 0;
    /// The control alone, for a panel: the name and the message stand beside it and are the panel's
    virtual std::unique_ptr<FieldRow> makeCompact() const = 0;
    /// Whether Enter in it means "done"
    virtual bool hasEnter() const { return false; }
    /// How long a panel waits after a change of the user for further ones
    virtual unsigned changeDelayMs() const { return 0; }
    /// For a bar. The host lives longer
    virtual std::unique_ptr<BarControl> makeBarControl(BarHost& host) const = 0;

protected:
    Field() = default;

private:
    friend std::shared_ptr<const Field> readField(json::Object options);
    std::string kind;
    std::string id;
    std::string label;
    std::string shortLabel;
    std::string description;
    json::Value defaultValue;
};

/// A field in a form, and what else is asked about its value
struct FormField {
    std::shared_ptr<const Field> field;
    /// What the user reads if the value is refused, or an empty text. `values` has those of all fields. May be empty
    std::function<std::string(const json::Value& value, const json::Object& values)> check{};
};

struct FieldKind {
    const char* name;
    /// Takes the options which only this kind has. @throw FormError
    std::unique_ptr<Field> (*make)(FieldOptions& options);
    /// Used if the author gives no default. nullptr: there has to be one
    json::Value (*defaultOf)(const Field& field);
};

std::span<const FieldKind> fieldKinds();

/// @throw FormError
std::shared_ptr<const Field> readField(json::Object options);

// The kinds, each in a file with what belongs to it
extern const FieldKind SWITCH_FIELD;
extern const FieldKind TEXT_FIELD;
extern const FieldKind NUMBER_FIELD;
extern const FieldKind CHOICE_FIELD;
extern const FieldKind COLOR_FIELD;
extern const FieldKind FONT_FIELD;
extern const FieldKind FILE_FIELD;

}  // namespace xoj::form
