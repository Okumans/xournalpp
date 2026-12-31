#include <cmath>       // for lround
#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <utility>     // for pair

#include <adwaita.h>

#include "gui/FontWindows.h"            // for setFont, getFont, shownFont
#include "gui/widgets/DialogButtons.h"  // for keepWhileAsking
#include "util/GtkUtil.h"               // for setAccessibleNameAndValue
#include "util/raii/AliveFlag.h"        // for AliveFlag
#include "util/raii/CStringWrapper.h"   // for OwnedCString
#include "util/raii/GObjectSPtr.h"      // for GObjectSPtr

#include "BarControl.h"
#include "Field.h"
#include "FieldRow.h"

namespace xoj::form {
namespace {

constexpr double LARGEST_SIZE = 10000;

using xoj::fonts::Description;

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

Description describeFont(const json::Value& value) {
    const auto font = toFont(value);
    Description description(pango_font_description_from_string(font->first.c_str()));
    pango_font_description_set_size(description.get(), static_cast<int>(std::lround(font->second * PANGO_SCALE)));
    return description;
}

json::Value valueOf(const PangoFontDescription* chosen) {
    const Description description(pango_font_description_copy(chosen));
    const double size = static_cast<double>(pango_font_description_get_size(chosen)) / PANGO_SCALE;
    pango_font_description_unset_fields(description.get(), PANGO_FONT_MASK_SIZE);
    const auto name = xoj::util::OwnedCString::assumeOwnership(pango_font_description_to_string(description.get()));
    return fontValue(name.get(), std::round(size * 1000) / 1000);
}

/// The names of fonts are long: they are cut in place of pushing the panel wider
void cutLabelsIn(GtkWidget* widget) {
    if (GTK_IS_LABEL(widget)) {
        gtk_label_set_ellipsize(GTK_LABEL(widget), PANGO_ELLIPSIZE_END);
    }
    for (GtkWidget* c = gtk_widget_get_first_child(widget); c; c = gtk_widget_get_next_sibling(c)) {
        cutLabelsIn(c);
    }
}

/// The button which shows the font, in a row of the Preferences or alone
class FontRow final: public FieldRow {
public:
    FontRow(const Field& field, bool alone): FieldRow(alone ? newButton(field) : adw_action_row_new()) {
        if (!alone) {
            describe(field);
        }
        button = GTK_FONT_DIALOG_BUTTON(alone ? getWidget() : newButton(field));
        gtk_widget_set_valign(GTK_WIDGET(button), GTK_ALIGN_CENTER);
        if (alone) {
            cutLabelsIn(GTK_WIDGET(button));
        } else {
            adw_action_row_add_suffix(ADW_ACTION_ROW(getWidget()), GTK_WIDGET(button));
            adw_action_row_set_activatable_widget(ADW_ACTION_ROW(getWidget()), GTK_WIDGET(button));
        }
        setControl(GTK_WIDGET(button), field.getLabel());
        changesWith(GTK_WIDGET(button), "notify::font-desc");
    }
    /// The button in it cannot be pressed while its window is open
    bool isBusy() const override { return !gtk_widget_get_sensitive(gtk_widget_get_first_child(GTK_WIDGET(button))); }
    void adopt(const Field& field) override {
        gtk_font_dialog_set_title(gtk_font_dialog_button_get_dialog(button), field.getLabel().c_str());
    }

private:
    static GtkWidget* newButton(const Field& field) {
        GtkFontDialog* dialog = gtk_font_dialog_new();
        gtk_font_dialog_set_title(dialog, field.getLabel().c_str());
        GtkWidget* button = gtk_font_dialog_button_new(dialog);
        xoj::gui::keepWhileAsking(GTK_FONT_DIALOG_BUTTON(button));
        return button;
    }
    void display(const json::Value& value) override { xoj::fonts::setFont(button, describeFont(value).get()); }
    json::Value read() const override {
        const auto chosen = xoj::fonts::getFont(button);
        return chosen ? valueOf(chosen.get()) : getValue();
    }

    GtkFontDialogButton* button;
};

/// The click opens the window for fonts
class FontInBar final: public BarControl {
public:
    FontInBar(BarHost& host, const Field& field): BarControl(host), field(field) {
        widget = gtk_button_new();
        gtk_widget_add_css_class(widget, "flat");
        label = newCutLabel();
        gtk_button_set_child(GTK_BUTTON(widget), label);
        gtk_widget_set_focus_on_click(widget, false);
        gtk_widget_set_tooltip_text(widget, tooltipOf(field).c_str());
        host.on(widget, "clicked", [this]() { ask(); });
    }
    ~FontInBar() override {
        if (asking) {
            g_cancellable_cancel(asking.get());
        }
    }
    void show(const json::Value& value) override {
        shown = value;
        const auto text =
                xoj::util::OwnedCString::assumeOwnership(pango_font_description_to_string(describeFont(value).get()));
        gtk_label_set_text(GTK_LABEL(label), text.get());
        xoj::util::gtk::setAccessibleNameAndValue(widget, field.getLabel(), text.get());
    }

private:
    void ask() {
        if (asking) {
            return;
        }
        const xoj::util::GObjectSPtr<GtkFontDialog> dialog(gtk_font_dialog_new(), xoj::util::adopt);
        gtk_font_dialog_set_title(dialog.get(), field.getLabel().c_str());
        asking.reset(g_cancellable_new(), xoj::util::adopt);
        GtkRoot* root = gtk_widget_get_root(widget);
        const auto done = +[](GObject* source, GAsyncResult* result, gpointer d) {
            const std::unique_ptr<std::function<void(PangoFontDescription*)>> answer(
                    static_cast<std::function<void(PangoFontDescription*)>*>(d));
            const Description chosen(gtk_font_dialog_choose_font_finish(GTK_FONT_DIALOG(source), result, nullptr));
            (*answer)(chosen.get());
        };
        // GTK may answer after this object is gone
        gtk_font_dialog_choose_font(
                dialog.get(), GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : nullptr,
                xoj::fonts::shownFont(describeFont(shown).get()).get(), asking.get(), done,
                new std::function<void(PangoFontDescription*)>(alive.bind([this](PangoFontDescription* chosen) {
                    asking.reset();
                    if (chosen) {
                        host.choose(valueOf(xoj::fonts::chosenFont(describeFont(shown).get(), chosen).get()));
                    }
                })));
    }

    const Field& field;
    GtkWidget* label;
    json::Value shown;
    xoj::util::GObjectSPtr<GCancellable> asking;  ///< While the window is open
    xoj::util::AliveFlag alive;
};

class FontField final: public Field {
public:
    std::optional<json::Value> accept(const json::Value& value) const override {
        auto font = toFont(value);
        return font ? std::optional(fontValue(std::move(font->first), font->second)) : std::nullopt;
    }
    std::string describeValues() const override { return "a font such as { name = \"Sans Bold\", size = 12 }"; }
    std::unique_ptr<FieldRow> makeRow() const override { return std::make_unique<FontRow>(*this, false); }
    std::unique_ptr<FieldRow> makeCompact() const override { return std::make_unique<FontRow>(*this, true); }
    std::unique_ptr<BarControl> makeBarControl(BarHost& host) const override {
        return std::make_unique<FontInBar>(host, *this);
    }
};

}  // namespace

const FieldKind FONT_FIELD = {
        "font", [](FieldOptions&) -> std::unique_ptr<Field> { return std::make_unique<FontField>(); }, nullptr};

}  // namespace xoj::form
