#include <cmath>    // for lround
#include <memory>   // for unique_ptr
#include <utility>  // for pair

#include <adwaita.h>

#include "util/raii/CStringWrapper.h"  // for OwnedCString

#include "Field.h"
#include "FieldRow.h"

namespace xoj::form {
namespace {

constexpr double LARGEST_SIZE = 10000;

struct DescriptionDeleter {
    void operator()(PangoFontDescription* d) const { pango_font_description_free(d); }
};
using Description = std::unique_ptr<PangoFontDescription, DescriptionDeleter>;

std::optional<std::pair<std::string, double>> toFont(const json::Value& value) {
    const auto* table = std::get_if<json::Object>(&value.data);
    if (!table || table->size() != 2) {
        return std::nullopt;
    }
    const auto* name = find(*table, "name");
    const auto* size = find(*table, "size");
    const auto* text = name ? std::get_if<std::string>(&name->data) : nullptr;
    if (!text || text->empty() || !size) {
        return std::nullopt;
    }
    double points = 0;
    if (const auto* whole = std::get_if<int64_t>(&size->data)) {
        points = static_cast<double>(*whole);
    } else if (const auto* number = std::get_if<double>(&size->data)) {
        points = *number;
    }
    if (!(points > 0 && points <= LARGEST_SIZE)) {
        return std::nullopt;
    }
    return std::pair(*text, points);
}

json::Value fontValue(std::string name, double size) {
    json::Object font;
    font.push_back({"name", {std::move(name)}});
    font.push_back({"size", numberValue(size)});
    return {std::move(font)};
}

class FontRow final: public FieldRow {
public:
    explicit FontRow(const Field& field): FieldRow(adw_action_row_new()) {
        describe(field);
        GtkFontDialog* dialog = gtk_font_dialog_new();
        gtk_font_dialog_set_title(dialog, field.getLabel().c_str());
        button = GTK_FONT_DIALOG_BUTTON(gtk_font_dialog_button_new(dialog));
        gtk_widget_set_valign(GTK_WIDGET(button), GTK_ALIGN_CENTER);
        adw_action_row_add_suffix(ADW_ACTION_ROW(getWidget()), GTK_WIDGET(button));
        adw_action_row_set_activatable_widget(ADW_ACTION_ROW(getWidget()), GTK_WIDGET(button));
        setControl(GTK_WIDGET(button), field.getLabel());
        changesWith(GTK_WIDGET(button), "notify::font-desc");
    }

private:
    void display(const json::Value& value) override {
        const auto font = toFont(value);
        const Description description(pango_font_description_from_string(font->first.c_str()));
        pango_font_description_set_size(description.get(), static_cast<int>(std::lround(font->second * PANGO_SCALE)));
        gtk_font_dialog_button_set_font_desc(button, description.get());
    }
    json::Value read() const override {
        const PangoFontDescription* chosen = gtk_font_dialog_button_get_font_desc(button);
        if (!chosen) {
            return getValue();
        }
        const Description description(pango_font_description_copy(chosen));
        const double size = static_cast<double>(pango_font_description_get_size(chosen)) / PANGO_SCALE;
        pango_font_description_unset_fields(description.get(), PANGO_FONT_MASK_SIZE);
        const auto name = xoj::util::OwnedCString::assumeOwnership(pango_font_description_to_string(description.get()));
        return fontValue(name.get(), std::round(size * 1000) / 1000);
    }

    GtkFontDialogButton* button;
};

class FontField final: public Field {
public:
    std::optional<json::Value> accept(const json::Value& value) const override {
        auto font = toFont(value);
        return font ? std::optional(fontValue(std::move(font->first), font->second)) : std::nullopt;
    }
    std::string describeValues() const override { return "a font such as { name = \"Sans Bold\", size = 12 }"; }
    std::unique_ptr<FieldRow> makeRow() const override { return std::make_unique<FontRow>(*this); }
};

}  // namespace

const FieldKind FONT_FIELD = {
        "font", [](FieldOptions&) -> std::unique_ptr<Field> { return std::make_unique<FontField>(); }, nullptr};

}  // namespace xoj::form
