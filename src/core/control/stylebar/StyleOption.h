/*
 * Xournal++
 *
 * Something a tool can be set to which the application does not know: a field and its value
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "util/Json.h"  // for Value

namespace xoj::form {
class Field;
struct PickedFile;
}  // namespace xoj::form

namespace xoj::stylebar {

/// The same object as long as it is the same field: the bar keeps its control so long. It may outlive the tool
class StyleOption {
public:
    virtual ~StyleOption() = default;

    virtual const xoj::form::Field& getField() const = 0;
    virtual xoj::json::Value getValue() const = 0;
    /// @param picked the file, if the user picked one. @return why the value was refused, or an empty text
    virtual std::string store(const xoj::json::Value& value, const xoj::form::PickedFile* picked) = 0;
    /// Tells the user why a value was refused
    virtual void tell(const std::string& refusal) = 0;
};

}  // namespace xoj::stylebar
