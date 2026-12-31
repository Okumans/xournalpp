#include <array>    // for array
#include <cmath>    // for lround
#include <cstdint>  // for int64_t
#include <cstdio>   // for snprintf

#include <adwaita.h>

#include "gui/widgets/DialogButtons.h"  // for keepWhileAsking

#include "BarControl.h"
#include "Field.h"
#include "FieldRow.h"

namespace xoj::form {
namespace {

constexpr int64_t WHITE = 0xffffff;

/// The button which shows the color, in a row of the Preferences or alone
class ColorRow final: public FieldRow {
public:
    ColorRow(const Field& field, bool alone): FieldRow(alone ? newButton(field) : adw_action_row_new()), alone(alone) {
        if (!alone) {
            describe(field);
        }
        button = GTK_COLOR_DIALOG_BUTTON(alone ? getWidget() : newButton(field));
        gtk_widget_set_valign(GTK_WIDGET(button), GTK_ALIGN_CENTER);
        if (!alone) {
            adw_action_row_add_suffix(ADW_ACTION_ROW(getWidget()), GTK_WIDGET(button));
            adw_action_row_set_activatable_widget(ADW_ACTION_ROW(getWidget()), GTK_WIDGET(button));
        }
        setControl(GTK_WIDGET(button), field.getLabel());
        changesWith(GTK_WIDGET(button), "notify::rgba");
        g_signal_connect(button, "notify::rgba", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer self) {
                             auto* row = static_cast<ColorRow*>(self);
                             row->name(std::get<int64_t>(row->read().data));
                         }),
                         this);
    }
    bool standsBeside() const override { return alone; }
    /// The button in it cannot be pressed while its window is open
    bool isBusy() const override { return !gtk_widget_get_sensitive(gtk_widget_get_first_child(GTK_WIDGET(button))); }
    void adopt(const Field& field) override {
        gtk_color_dialog_set_title(gtk_color_dialog_button_get_dialog(button), field.getLabel().c_str());
    }

private:
    static GtkWidget* newButton(const Field& field) {
        GtkColorDialog* dialog = gtk_color_dialog_new();
        gtk_color_dialog_set_title(dialog, field.getLabel().c_str());
        gtk_color_dialog_set_with_alpha(dialog, false);
        GtkWidget* button = gtk_color_dialog_button_new(dialog);
        xoj::gui::keepWhileAsking(GTK_COLOR_DIALOG_BUTTON(button));
        return button;
    }

    void display(const json::Value& value) override {
        const auto color = std::get<int64_t>(value.data);
        const auto part = [color](int shift) { return static_cast<float>((color >> shift) & 0xff) / 255.f; };
        const GdkRGBA rgba{part(16), part(8), part(0), 1.f};
        gtk_color_dialog_button_set_rgba(button, &rgba);
        name(color);  // Also if it is the color it had
    }
    json::Value read() const override {
        const GdkRGBA* rgba = gtk_color_dialog_button_get_rgba(button);
        const auto part = [](float f) { return static_cast<int64_t>(std::lround(f * 255.f)); };
        return {part(rgba->red) << 16 | part(rgba->green) << 8 | part(rgba->blue)};
    }
    /// The button shows the color and nothing else
    void name(int64_t color) {
        std::array<char, 16> text{};
        std::snprintf(text.data(), text.size(), "#%06x", static_cast<unsigned>(color));
        gtk_widget_set_tooltip_text(GTK_WIDGET(button), text.data());
        sayValue(text.data());
    }

    GtkColorDialogButton* button;
    bool alone;
};

class ColorInBar final: public BarControl {
public:
    ColorInBar(BarHost& host, const Field& field): BarControl(host) {
        widget = host.newColorButton(
                field.getLabel().c_str(), tooltipOf(field).c_str(), [this]() { return shown; },
                [this](Color color) {
                    this->host.choose({static_cast<int64_t>(static_cast<uint32_t>(color) & WHITE)});
                });
    }
    void show(const json::Value& value) override {
        shown = Color(static_cast<uint32_t>(std::get<int64_t>(value.data)) | OPAQUE);
    }

private:
    static constexpr uint32_t OPAQUE = 0xff000000U;
    Color shown = Colors::black;
};

class ColorField final: public Field {
public:
    std::optional<json::Value> accept(const json::Value& value) const override {
        const auto* color = std::get_if<int64_t>(&value.data);
        return color && *color >= 0 && *color <= WHITE ? std::optional(value) : std::nullopt;
    }
    std::string describeValues() const override { return "a color from 0x000000 to 0xffffff"; }
    std::unique_ptr<FieldRow> makeRow() const override { return std::make_unique<ColorRow>(*this, false); }
    std::unique_ptr<FieldRow> makeCompact() const override { return std::make_unique<ColorRow>(*this, true); }
    std::unique_ptr<BarControl> makeBarControl(BarHost& host) const override {
        return std::make_unique<ColorInBar>(host, *this);
    }
};

}  // namespace

const FieldKind COLOR_FIELD = {
        "color", [](FieldOptions&) -> std::unique_ptr<Field> { return std::make_unique<ColorField>(); }, nullptr};

}  // namespace xoj::form
