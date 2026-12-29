#include "Field.h"

#include <algorithm>  // for find_if
#include <array>      // for array
#include <cmath>      // for abs, trunc
#include <utility>    // for move

#include "BarControl.h"


namespace xoj::form {

const json::Value* find(const json::Object& object, std::string_view name) {
    const auto it = std::find_if(object.begin(), object.end(), [name](const auto& m) { return m.name == name; });
    return it == object.end() ? nullptr : &it->value;
}

void put(json::Object& object, std::string_view name, json::Value value) {
    if (const auto* there = find(object, name)) {
        const_cast<json::Value*>(there)->data = std::move(value.data);
    } else {
        object.push_back({std::string(name), std::move(value)});
    }
}

bool isSame(const json::Value& a, const json::Value& b) { return json::write(a) == json::write(b); }

json::Value numberValue(double number) {
    constexpr double EXACT = 9007199254740992.0;  // 2^53
    if (std::trunc(number) == number && std::abs(number) <= EXACT) {
        return {static_cast<int64_t>(number)};
    }
    return {number};
}

std::optional<json::Value> FieldOptions::take(std::string_view name) {
    const auto it = std::find_if(options.begin(), options.end(), [name](const auto& m) { return m.name == name; });
    if (it == options.end()) {
        return std::nullopt;
    }
    json::Value value = std::move(it->value);
    options.erase(it);
    return value;
}

std::string FieldOptions::takeText(std::string_view name) {
    auto value = take(name);
    if (!value) {
        return {};
    }
    if (auto* text = std::get_if<std::string>(&value->data)) {
        return std::move(*text);
    }
    throw FormError("\"" + std::string(name) + "\" must be a text");
}

std::optional<double> FieldOptions::takeNumber(std::string_view name) {
    const auto value = take(name);
    if (!value) {
        return std::nullopt;
    }
    if (const auto* whole = std::get_if<int64_t>(&value->data)) {
        return static_cast<double>(*whole);
    }
    if (const auto* number = std::get_if<double>(&value->data)) {
        return *number;
    }
    throw FormError("\"" + std::string(name) + "\" must be a number");
}

bool FieldOptions::takeBool(std::string_view name, bool fallback) {
    const auto value = take(name);
    if (!value) {
        return fallback;
    }
    if (const auto* on = std::get_if<bool>(&value->data)) {
        return *on;
    }
    throw FormError("\"" + std::string(name) + "\" must be true or false");
}

json::Value Field::effective(const json::Value* stored) const {
    if (stored) {
        if (auto value = repair(*stored)) {
            return std::move(*value);
        }
    }
    return defaultValue;
}

std::unique_ptr<BarControl> Field::makeBarControl(BarHost&) const { return nullptr; }

std::span<const FieldKind> fieldKinds() {
    static const std::array KINDS = {SWITCH_FIELD, TEXT_FIELD, NUMBER_FIELD, CHOICE_FIELD,
                                     COLOR_FIELD,  FONT_FIELD, FILE_FIELD};
    return KINDS;
}

std::shared_ptr<const Field> readField(json::Object given) {
    constexpr size_t MAX_ID_BYTES = 128;
    FieldOptions options(std::move(given));
    const std::string kindName = options.takeText("kind");
    const auto kinds = fieldKinds();
    const auto kind = std::find_if(kinds.begin(), kinds.end(), [&](const auto& k) { return k.name == kindName; });
    if (kind == kinds.end()) {
        std::string names;
        for (const FieldKind& k: kinds) {
            names += std::string(names.empty() ? "" : ", ") + "\"" + k.name + "\"";
        }
        throw FormError((kindName.empty() ? "it needs \"kind\"" : "there is no kind \"" + kindName + "\"") +
                        ": the kinds are " + names);
    }
    std::string id = options.takeText("id");
    const auto isAllowed = [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
               c == '.';
    };
    if (id.empty() || id.size() > MAX_ID_BYTES || !std::all_of(id.begin(), id.end(), isAllowed)) {
        throw FormError("it needs an \"id\" of 1 to 128 letters, digits, \"-\", \"_\" and \".\"");
    }
    std::string label = options.takeText("label");
    if (label.empty()) {
        throw FormError("it needs a \"label\"");
    }
    std::string shortLabel = options.takeText("shortLabel");
    std::string description = options.takeText("description");
    const auto wanted = options.take("default");

    std::unique_ptr<Field> field = kind->make(options);
    if (!options.rest().empty()) {
        throw FormError("a " + kindName + " has no option \"" + options.rest().front().name + "\"");
    }
    field->id = std::move(id);
    field->label = std::move(label);
    field->shortLabel = std::move(shortLabel);
    field->description = std::move(description);
    if (wanted) {
        auto value = field->accept(*wanted);
        if (!value) {
            throw FormError("\"default\" must be " + field->describeValues());
        }
        field->defaultValue = std::move(*value);
    } else if (kind->defaultOf) {
        field->defaultValue = kind->defaultOf(*field);
    } else {
        throw FormError("it needs a \"default\": " + field->describeValues());
    }
    return field;
}

}  // namespace xoj::form
