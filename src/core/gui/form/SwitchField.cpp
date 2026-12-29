#include <adwaita.h>

#include "Field.h"
#include "FieldRow.h"

namespace xoj::form {
namespace {

class SwitchRow final: public FieldRow {
public:
    explicit SwitchRow(const Field& field): FieldRow(adw_switch_row_new()) {
        describe(field);
        changesWith(getWidget(), "notify::active");
    }

private:
    void display(const json::Value& value) override {
        adw_switch_row_set_active(ADW_SWITCH_ROW(getWidget()), std::get<bool>(value.data));
    }
    json::Value read() const override { return {adw_switch_row_get_active(ADW_SWITCH_ROW(getWidget())) != 0}; }
};

class SwitchField final: public Field {
public:
    std::optional<json::Value> accept(const json::Value& value) const override {
        return std::holds_alternative<bool>(value.data) ? std::optional(value) : std::nullopt;
    }
    std::string describeValues() const override { return "true or false"; }
    std::unique_ptr<FieldRow> makeRow() const override { return std::make_unique<SwitchRow>(*this); }
};

}  // namespace

const FieldKind SWITCH_FIELD = {"switch",
                                [](FieldOptions&) -> std::unique_ptr<Field> { return std::make_unique<SwitchField>(); },
                                [](const Field&) { return json::Value{false}; }};

}  // namespace xoj::form
