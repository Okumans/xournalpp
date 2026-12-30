#include <algorithm>  // for any_of, replace_if

#include <adwaita.h>

#include "util/GtkUtil.h"  // for setAccessibleNameAndValue
#include "util/i18n.h"     // for _

#include "BarControl.h"
#include "Field.h"
#include "FieldRow.h"

namespace xoj::form {
namespace {

bool isControl(unsigned char c) { return c < 0x20 || c == 0x7f; }

/// A pasted text can have several lines
std::string onOneLine(std::string text) {
    std::replace_if(text.begin(), text.end(), isControl, ' ');
    return text;
}

class TextRow final: public FieldRow {
public:
    explicit TextRow(const Field& field): FieldRow(adw_entry_row_new()) {
        describe(field);
        changesWith(getWidget(), "changed");
        useTextOf(getWidget());
    }

private:
    void display(const json::Value& value) override {
        gtk_editable_set_text(GTK_EDITABLE(getWidget()), std::get<std::string>(value.data).c_str());
    }
    json::Value read() const override { return {onOneLine(gtk_editable_get_text(GTK_EDITABLE(getWidget())))}; }
};

class TextInBar final: public BarControl {
public:
    TextInBar(BarHost& host, const Field& field):
            BarControl(host), field(field), entry(host, field, [](const std::string& text) {
                return BarEntry::Reading{json::Value{onOneLine(text)}, {}};
            }) {
        GtkWidget* content = newMenuContent(field);
        gtk_box_append(GTK_BOX(content), entry.getWidget());
        const auto menu = host.newMenu(content);
        widget = menu.button;
        entry.closeWith(menu.popover);
        label = newCutLabel();
        gtk_menu_button_set_child(GTK_MENU_BUTTON(widget), label);
        gtk_widget_set_tooltip_text(widget, tooltipOf(field).c_str());
    }
    void show(const json::Value& value) override {
        const auto& text = std::get<std::string>(value.data);
        const std::string seen = text.find_first_not_of(' ') == std::string::npos ? _("Empty") : text;
        gtk_label_set_text(GTK_LABEL(label), seen.c_str());
        xoj::util::gtk::setAccessibleNameAndValue(widget, field.getLabel(), seen);
        entry.show(text);
    }

private:
    const Field& field;
    BarEntry entry;
    GtkWidget* label;
};

class TextField final: public Field {
public:
    explicit TextField(bool required): required(required) {}

    std::optional<json::Value> accept(const json::Value& value) const override {
        const auto* text = std::get_if<std::string>(&value.data);
        return text && std::none_of(text->begin(), text->end(), isControl) ? std::optional(value) : std::nullopt;
    }
    std::optional<json::Value> repair(const json::Value& value) const override {
        const auto* text = std::get_if<std::string>(&value.data);
        return text ? std::optional(json::Value{onOneLine(*text)}) : std::nullopt;
    }
    std::string describeValues() const override { return "a text of one line"; }
    std::string refusal(const json::Value& value) const override {
        const bool empty = std::get<std::string>(value.data).find_first_not_of(' ') == std::string::npos;
        return required && empty ? _("Enter something here") : "";
    }
    std::unique_ptr<FieldRow> makeRow() const override { return std::make_unique<TextRow>(*this); }
    std::unique_ptr<BarControl> makeBarControl(BarHost& host) const override {
        return std::make_unique<TextInBar>(host, *this);
    }

private:
    bool required;
};

}  // namespace

const FieldKind TEXT_FIELD = {"text",
                              [](FieldOptions& options) -> std::unique_ptr<Field> {
                                  return std::make_unique<TextField>(options.takeBool("required", false));
                              },
                              [](const Field&) { return json::Value{std::string()}; }};

}  // namespace xoj::form
