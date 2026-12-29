#include <algorithm>  // for clamp
#include <cmath>      // for abs, isfinite, pow, round

#include <adwaita.h>

#include "Field.h"
#include "FieldRow.h"

namespace xoj::form {
namespace {

constexpr int MOST_DIGITS = 6;
constexpr double LARGEST = 1e9;

double roundTo(double number, int digits) {
    const double scale = std::pow(10.0, digits);
    return std::round(number * scale) / scale;
}

bool hasDigits(double number, int digits) {
    return std::abs(roundTo(number, digits) - number) <= 1e-9 * std::abs(number);
}

std::string print(double number) { return json::write(numberValue(number)).value_or(""); }

std::optional<double> toNumber(const json::Value& value) {
    if (const auto* whole = std::get_if<int64_t>(&value.data)) {
        return static_cast<double>(*whole);
    }
    const auto* number = std::get_if<double>(&value.data);
    return number && std::isfinite(*number) ? std::optional(*number) : std::nullopt;
}

struct Range {
    std::optional<double> min;
    std::optional<double> max;
    double step = 1;
    int digits = 0;

    double lowest() const { return min.value_or(-LARGEST); }
    double highest() const { return max.value_or(LARGEST); }
};

class NumberRow final: public FieldRow {
public:
    NumberRow(const Field& field, const Range& range):
            FieldRow(adw_spin_row_new_with_range(range.lowest(), range.highest(), range.step)), digits(range.digits) {
        adw_spin_row_set_digits(spin(), static_cast<guint>(digits));
        adw_spin_row_set_numeric(spin(), true);
        describe(field);
        changesWith(getWidget(), "notify::value");
        useTextOf(getWidget());
    }
    void commit() override { adw_spin_row_update(spin()); }

private:
    AdwSpinRow* spin() const { return ADW_SPIN_ROW(getWidget()); }
    void display(const json::Value& value) override { adw_spin_row_set_value(spin(), toNumber(value).value_or(0)); }
    json::Value read() const override { return numberValue(roundTo(adw_spin_row_get_value(spin()), digits)); }

    int digits;
};

class NumberField final: public Field {
public:
    explicit NumberField(const Range& range): range(range) {}

    std::optional<json::Value> accept(const json::Value& value) const override {
        const auto number = toNumber(value);
        if (!number || *number < range.lowest() || *number > range.highest() ||
            (range.digits == 0 && std::round(*number) != *number)) {
            return std::nullopt;
        }
        return numberValue(roundTo(*number, range.digits));
    }
    std::optional<json::Value> repair(const json::Value& value) const override {
        const auto number = toNumber(value);
        return number ? std::optional(numberValue(
                                roundTo(std::clamp(*number, range.lowest(), range.highest()), range.digits))) :
                        std::nullopt;
    }
    std::string describeValues() const override {
        const std::string text = range.digits == 0 ? "a whole number" : "a number";
        if (range.min && range.max) {
            return text + " from " + print(*range.min) + " to " + print(*range.max);
        }
        if (range.min) {
            return text + " of at least " + print(*range.min);
        }
        return range.max ? text + " of at most " + print(*range.max) : text;
    }
    std::unique_ptr<FieldRow> makeRow() const override { return std::make_unique<NumberRow>(*this, range); }

private:
    Range range;
};

std::unique_ptr<Field> readNumberField(FieldOptions& options) {
    Range range;
    range.min = options.takeNumber("min");
    range.max = options.takeNumber("max");
    range.step = options.takeNumber("step").value_or(1);
    if (!(range.step >= std::pow(10.0, -MOST_DIGITS) && range.step <= LARGEST)) {
        throw FormError("\"step\" must be a number from 0.000001 to 1000000000");
    }
    while (range.digits < MOST_DIGITS && !hasDigits(range.step, range.digits)) {
        ++range.digits;
    }
    for (const auto& [name, bound]: {std::pair("min", range.min), std::pair("max", range.max)}) {
        if (bound && !(std::abs(*bound) <= LARGEST)) {
            throw FormError("\"" + std::string(name) + "\" must be between -1000000000 and 1000000000");
        }
        if (bound && !hasDigits(*bound, range.digits)) {
            throw FormError("\"" + std::string(name) + "\" has more decimals than \"step\"");
        }
    }
    if (!(range.lowest() < range.highest())) {
        throw FormError("\"min\" must be less than \"max\"");
    }
    return std::make_unique<NumberField>(range);
}

}  // namespace

const FieldKind NUMBER_FIELD = {"number", readNumberField, nullptr};

}  // namespace xoj::form
