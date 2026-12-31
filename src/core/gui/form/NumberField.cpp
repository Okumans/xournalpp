#include <algorithm>  // for clamp
#include <cmath>      // for abs, isfinite, pow, round

#include <adwaita.h>

#include "util/GtkUtil.h"              // for setAccessibleLabel
#include "util/i18n.h"                 // for _, _F, FS
#include "util/raii/CStringWrapper.h"  // for OwnedCString

#include "BarControl.h"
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

class NumberCompact final: public FieldRow {
public:
    explicit NumberCompact(const Range& range):
            FieldRow(gtk_spin_button_new_with_range(range.lowest(), range.highest(), range.step)),
            digits(range.digits) {
        gtk_spin_button_set_digits(spin(), static_cast<guint>(digits));
        gtk_spin_button_set_numeric(spin(), true);
        // Narrow: the panel can be 180 px, and the name stands beside it. As wide as the longest bound, within limits
        size_t longest = 0;
        for (const double bound: {range.lowest(), range.highest()}) {
            longest = std::max(longest, static_cast<size_t>(std::snprintf(nullptr, 0, "%.*f", digits, bound)));
        }
        const int chars = static_cast<int>(std::clamp<size_t>(longest, 2, 6));
        gtk_editable_set_width_chars(GTK_EDITABLE(getWidget()), chars);
        gtk_editable_set_max_width_chars(GTK_EDITABLE(getWidget()), chars);
        changesWith(getWidget(), "notify::value");
        useTextOf(getWidget());
    }
    bool standsBeside() const override { return true; }
    void commit() override { gtk_spin_button_update(spin()); }
    std::optional<std::string> takeUnfinished() override {
        const std::string typed = gtk_editable_get_text(GTK_EDITABLE(getWidget()));
        gtk_spin_button_set_value(spin(), gtk_spin_button_get_value(spin()));  // The text of the value
        return typed == gtk_editable_get_text(GTK_EDITABLE(getWidget())) ? std::nullopt : std::optional(typed);
    }
    void resume(const std::string& unfinished) override {
        gtk_editable_set_text(GTK_EDITABLE(getWidget()), unfinished.c_str());
    }
    /// A number which is not finished is no value: it stays as text, and is not taken over because its block moves
    std::function<bool()> keepKeyboard(GtkWidget* of) override {
        auto giveBack = keepCursor(of);
        const std::string typed = gtk_editable_get_text(GTK_EDITABLE(getWidget()));
        gtk_spin_button_set_value(spin(), gtk_spin_button_get_value(spin()));  // The text of the value
        return [this, typed, giveBack = std::move(giveBack)]() {
            gtk_editable_set_text(GTK_EDITABLE(getWidget()), typed.c_str());
            return giveBack();
        };
    }

private:
    GtkSpinButton* spin() const { return GTK_SPIN_BUTTON(getWidget()); }
    void display(const json::Value& value) override { gtk_spin_button_set_value(spin(), toNumber(value).value_or(0)); }
    json::Value read() const override { return numberValue(roundTo(gtk_spin_button_get_value(spin()), digits)); }

    int digits;
};

/// "-", the number and "+". It is typed in the popover, which has a slider too if there are two bounds
class NumberInBar final: public BarControl {
public:
    NumberInBar(BarHost& host, const Field& field, const Range& range):
            BarControl(host),
            field(field),
            range(range),
            entry(host, field, [this](const std::string& text) { return read(text); }) {
        widget = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
        gtk_widget_add_css_class(widget, "style-bar-segmented");
        less = newStep("list-remove-symbolic", FS(_F("Decrease {1}") % field.getLabel()), -1);
        GtkWidget* content = newMenuContent(field);
        gtk_box_append(GTK_BOX(content), entry.getWidget());
        if (range.min && range.max) {
            slider = host.newSlider(
                    *range.min, *range.max, range.step,
                    [this](double number) {
                        entry.reset();  // The slider was moved after the typing
                        gtk_label_set_text(GTK_LABEL(label), textOf(number).c_str());
                    },
                    [this](double number) { this->host.choose(valueOf(number)); });
            xoj::util::gtk::setAccessibleLabel(slider.widget, field.getLabel().c_str());
            gtk_box_append(GTK_BOX(content), slider.widget);
        }
        const auto menu = host.newMenu(content);
        button = menu.button;
        entry.closeWith(menu.popover);
        label = gtk_label_new("");
        gtk_widget_add_css_class(label, "numeric");
        gtk_menu_button_set_child(GTK_MENU_BUTTON(button), label);
        gtk_widget_set_tooltip_text(button, tooltipOf(field).c_str());
        gtk_box_append(GTK_BOX(widget), less);
        gtk_box_append(GTK_BOX(widget), button);
        more = newStep("list-add-symbolic", FS(_F("Increase {1}") % field.getLabel()), 1);
        gtk_box_append(GTK_BOX(widget), more);
    }
    void show(const json::Value& value) override {
        shown = toNumber(value).value_or(0);
        const std::string text = textOf(shown);
        gtk_label_set_text(GTK_LABEL(label), text.c_str());
        xoj::util::gtk::setAccessibleNameAndValue(button, field.getLabel(), text);
        entry.show(text);
        if (slider.show) {
            slider.show(shown);
        }
        gtk_widget_set_sensitive(less, shown > range.lowest());
        gtk_widget_set_sensitive(more, shown < range.highest());
    }

private:
    GtkWidget* newStep(const char* icon, const std::string& name, int direction) {
        GtkWidget* step = gtk_button_new_from_icon_name(icon);
        gtk_widget_set_focus_on_click(step, false);
        gtk_widget_set_tooltip_text(step, name.c_str());
        xoj::util::gtk::setAccessibleLabel(step, name.c_str());
        host.on(step, "clicked", [this, direction]() { host.choose(valueOf(shown + direction * range.step)); });
        return step;
    }
    json::Value valueOf(double number) const {
        return numberValue(roundTo(std::clamp(number, range.lowest(), range.highest()), range.digits));
    }
    /// As the user writes numbers
    std::string textOf(double number) const {
        const auto text = xoj::util::OwnedCString::assumeOwnership(g_strdup_printf("%.*f", range.digits, number));
        return text.get();
    }
    BarEntry::Reading read(const std::string& text) const {
        char* end = nullptr;
        const double number = g_strtod(text.c_str(), &end);
        const bool isAll =
                end != text.c_str() && std::string_view(end).find_first_not_of(' ') == std::string_view::npos;
        if (!isAll || !std::isfinite(number)) {
            return {std::nullopt, _("Enter a number")};
        }
        return {valueOf(number), {}};
    }

    const Field& field;
    Range range;
    BarEntry entry;
    BarHost::Slider slider{};
    GtkWidget* less;
    GtkWidget* more;
    GtkWidget* button;
    GtkWidget* label;
    double shown = 0;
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
    std::unique_ptr<FieldRow> makeCompact() const override { return std::make_unique<NumberCompact>(range); }
    bool hasEnter() const override { return true; }
    std::unique_ptr<BarControl> makeBarControl(BarHost& host) const override {
        return std::make_unique<NumberInBar>(host, *this, range);
    }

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
