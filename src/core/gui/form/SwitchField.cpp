#include <adwaita.h>

#include "util/GtkUtil.h"  // for setAccessibleLabel

#include "BarControl.h"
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

class SwitchCompact final: public FieldRow {
public:
    SwitchCompact(): FieldRow(gtk_switch_new()) { changesWith(getWidget(), "notify::active"); }
    bool standsBeside() const override { return true; }

private:
    void display(const json::Value& value) override {
        gtk_switch_set_active(GTK_SWITCH(getWidget()), std::get<bool>(value.data));
    }
    json::Value read() const override { return {gtk_switch_get_active(GTK_SWITCH(getWidget())) != 0}; }
};

/// A button with the name of the field, tinted while it is on
class SwitchInBar final: public BarControl {
public:
    SwitchInBar(BarHost& host, const Field& field): BarControl(host) {
        button = GTK_TOGGLE_BUTTON(gtk_toggle_button_new());
        gtk_button_set_child(GTK_BUTTON(button), gtk_label_new(field.getShortLabel().c_str()));
        gtk_widget_set_tooltip_text(GTK_WIDGET(button), tooltipOf(field).c_str());
        xoj::util::gtk::setAccessibleLabel(GTK_WIDGET(button), field.getLabel().c_str());
        gtk_widget_set_focus_on_click(GTK_WIDGET(button), false);
        widget = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(widget, "style-bar-segmented");
        gtk_widget_add_css_class(widget, "style-bar-text-toggles");
        gtk_box_append(GTK_BOX(widget), GTK_WIDGET(button));
        host.on(button, "toggled", [this]() { this->host.choose({gtk_toggle_button_get_active(button) != 0}); });
    }
    bool needsName() const override { return false; }
    void show(const json::Value& value) override { gtk_toggle_button_set_active(button, std::get<bool>(value.data)); }

private:
    GtkToggleButton* button;
};

class SwitchField final: public Field {
public:
    std::optional<json::Value> accept(const json::Value& value) const override {
        return std::holds_alternative<bool>(value.data) ? std::optional(value) : std::nullopt;
    }
    std::string describeValues() const override { return "true or false"; }
    std::unique_ptr<FieldRow> makeRow() const override { return std::make_unique<SwitchRow>(*this); }
    std::unique_ptr<FieldRow> makeCompact() const override { return std::make_unique<SwitchCompact>(); }
    std::unique_ptr<BarControl> makeBarControl(BarHost& host) const override {
        return std::make_unique<SwitchInBar>(host, *this);
    }
};

}  // namespace

const FieldKind SWITCH_FIELD = {"switch",
                                [](FieldOptions&) -> std::unique_ptr<Field> { return std::make_unique<SwitchField>(); },
                                [](const Field&) { return json::Value{false}; }};

}  // namespace xoj::form
