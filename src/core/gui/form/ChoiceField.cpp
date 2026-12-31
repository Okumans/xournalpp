#include <algorithm>  // for any_of, find_if
#include <utility>    // for move
#include <vector>     // for vector

#include <adwaita.h>

#include "util/GtkUtil.h"  // for setAccessibleNameAndValue

#include "BarControl.h"
#include "Field.h"
#include "FieldRow.h"

namespace xoj::form {
namespace {

constexpr size_t MOST_CHOICES = 1000;

struct Choice {
    std::string id;
    std::string label;
};
using Choices = std::vector<Choice>;

guint indexOf(const Choices& choices, const json::Value& value) {
    const auto* id = std::get_if<std::string>(&value.data);
    const auto it = std::find_if(choices.begin(), choices.end(), [id](const Choice& c) { return id && c.id == *id; });
    return static_cast<guint>(it - choices.begin());
}

class ChoiceRow final: public FieldRow {
public:
    ChoiceRow(const Field& field, const Choices& choices): FieldRow(adw_combo_row_new()), choices(choices) {
        xoj::util::GObjectSPtr<GtkStringList> labels(gtk_string_list_new(nullptr), xoj::util::adopt);
        for (const Choice& choice: choices) {
            gtk_string_list_append(labels.get(), choice.label.c_str());
        }
        adw_combo_row_set_model(combo(), G_LIST_MODEL(labels.get()));
        describe(field);
        changesWith(getWidget(), "notify::selected");
    }

private:
    AdwComboRow* combo() const { return ADW_COMBO_ROW(getWidget()); }
    void display(const json::Value& value) override { adw_combo_row_set_selected(combo(), indexOf(choices, value)); }
    json::Value read() const override {
        const guint selected = adw_combo_row_get_selected(combo());
        return selected < choices.size() ? json::Value{choices[selected].id} : getValue();
    }

    Choices choices;
};

/// A label which is cut in place of pushing the panel wider
GtkListItemFactory* cutLabels() {
    GtkListItemFactory* factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup", G_CALLBACK(+[](GtkSignalListItemFactory*, GObject* item, gpointer) {
                         GtkWidget* label = gtk_label_new(nullptr);
                         gtk_label_set_xalign(GTK_LABEL(label), 0);
                         gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
                         gtk_list_item_set_child(GTK_LIST_ITEM(item), label);
                     }),
                     nullptr);
    g_signal_connect(factory, "bind", G_CALLBACK(+[](GtkSignalListItemFactory*, GObject* item, gpointer) {
                         auto* list = GTK_LIST_ITEM(item);
                         gtk_label_set_text(
                                 GTK_LABEL(gtk_list_item_get_child(list)),
                                 gtk_string_object_get_string(GTK_STRING_OBJECT(gtk_list_item_get_item(list))));
                     }),
                     nullptr);
    return factory;
}

class ChoiceCompact final: public FieldRow {
public:
    explicit ChoiceCompact(const Choices& choices): FieldRow(gtk_drop_down_new(nullptr, nullptr)), choices(choices) {
        xoj::util::GObjectSPtr<GtkStringList> labels(gtk_string_list_new(nullptr), xoj::util::adopt);
        for (const Choice& choice: choices) {
            gtk_string_list_append(labels.get(), choice.label.c_str());
        }
        const xoj::util::GObjectSPtr<GtkListItemFactory> factory(cutLabels(), xoj::util::adopt);
        gtk_drop_down_set_factory(dropDown(), factory.get());
        gtk_drop_down_set_model(dropDown(), G_LIST_MODEL(labels.get()));
        changesWith(getWidget(), "notify::selected");
    }

    /// Its list is open
    bool isBusy() const override {
        for (GtkWidget* c = gtk_widget_get_first_child(getWidget()); c; c = gtk_widget_get_next_sibling(c)) {
            if (GTK_IS_POPOVER(c)) {
                return gtk_widget_get_visible(c);
            }
        }
        return false;
    }

private:
    GtkDropDown* dropDown() const { return GTK_DROP_DOWN(getWidget()); }
    void display(const json::Value& value) override { gtk_drop_down_set_selected(dropDown(), indexOf(choices, value)); }
    json::Value read() const override {
        const guint selected = gtk_drop_down_get_selected(dropDown());
        return selected < choices.size() ? json::Value{choices[selected].id} : getValue();
    }

    Choices choices;
};

class ChoiceInBar final: public BarControl {
public:
    ChoiceInBar(BarHost& host, const Field& field, const Choices& choices):
            BarControl(host), field(field), choices(choices) {
        GtkWidget* content = newMenuContent(field);
        list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        GtkWidget* scrolled = gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scrolled), true);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scrolled), LIST_HEIGHT);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), list);
        gtk_box_append(GTK_BOX(content), scrolled);
        const auto menu = host.newMenu(content);
        widget = menu.button;
        popover = menu.popover;
        label = newCutLabel();
        gtk_menu_button_set_child(GTK_MENU_BUTTON(widget), label);
        gtk_widget_set_tooltip_text(widget, tooltipOf(field).c_str());
        host.on(popover, "show", [this]() { fill(); });
    }
    void show(const json::Value& value) override {
        chosen = indexOf(choices, value);
        const std::string& text = choices[chosen].label;
        gtk_label_set_text(GTK_LABEL(label), text.c_str());
        xoj::util::gtk::setAccessibleNameAndValue(widget, field.getLabel(), text);
        mark();
    }

private:
    static constexpr int LIST_HEIGHT = 320;

    /// There may be a thousand of them
    void fill() {
        if (!buttons.empty()) {
            return;
        }
        for (const Choice& choice: choices) {
            GtkWidget* button = gtk_button_new_with_label(choice.label.c_str());
            gtk_label_set_xalign(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(button))), 0);
            gtk_widget_add_css_class(button, "flat");
            gtk_widget_add_css_class(button, "style-bar-item");
            gtk_widget_set_focus_on_click(button, false);
            gtk_box_append(GTK_BOX(list), button);
            host.on(button, "clicked", [this, id = choice.id]() {
                gtk_popover_popdown(popover);
                host.choose({id});
            });
            buttons.push_back(button);
        }
        mark();
    }
    void mark() {
        for (size_t n = 0; n < buttons.size(); ++n) {
            if (n == chosen) {
                gtk_widget_add_css_class(buttons[n], "selected");
            } else {
                gtk_widget_remove_css_class(buttons[n], "selected");
            }
        }
    }

    const Field& field;
    Choices choices;
    GtkWidget* list;
    GtkWidget* label;
    GtkPopover* popover;
    std::vector<GtkWidget*> buttons;  ///< Empty until the list is seen
    size_t chosen = 0;
};

class ChoiceField final: public Field {
public:
    explicit ChoiceField(Choices choices): choices(std::move(choices)) {}

    std::optional<json::Value> accept(const json::Value& value) const override {
        return indexOf(choices, value) < choices.size() ? std::optional(value) : std::nullopt;
    }
    std::string describeValues() const override {
        constexpr size_t MOST_NAMED = 10;
        std::string text = "one of ";
        for (size_t n = 0; n < choices.size() && n < MOST_NAMED; ++n) {
            text += (n ? ", \"" : "\"") + choices[n].id + "\"";
        }
        return choices.size() > MOST_NAMED ? text + " and so on" : text;
    }
    std::unique_ptr<FieldRow> makeRow() const override { return std::make_unique<ChoiceRow>(*this, choices); }
    std::unique_ptr<FieldRow> makeCompact() const override { return std::make_unique<ChoiceCompact>(choices); }
    std::unique_ptr<BarControl> makeBarControl(BarHost& host) const override {
        return std::make_unique<ChoiceInBar>(host, *this, choices);
    }

    json::Value first() const { return {choices.front().id}; }

private:
    Choices choices;
};

Choice readChoice(const json::Value& given) {
    if (const auto* text = std::get_if<std::string>(&given.data)) {
        return {*text, *text};
    }
    const auto* table = std::get_if<json::Object>(&given.data);
    if (!table) {
        throw FormError("each of \"choices\" must be a text or { id = , label = }");
    }
    FieldOptions options(*table);
    Choice choice{options.takeText("id"), options.takeText("label")};
    if (!options.rest().empty()) {
        throw FormError("a choice has no option \"" + options.rest().front().name + "\"");
    }
    if (choice.label.empty()) {
        choice.label = choice.id;
    }
    return choice;
}

std::unique_ptr<Field> readChoiceField(FieldOptions& options) {
    const auto given = options.take("choices");
    const auto* list = given ? std::get_if<json::Array>(&given->data) : nullptr;
    if (!list || list->empty() || list->size() > MOST_CHOICES) {
        throw FormError("it needs \"choices\", a list of 1 to 1000");
    }
    Choices choices;
    choices.reserve(list->size());
    for (const json::Value& entry: *list) {
        Choice choice = readChoice(entry);
        if (choice.id.empty()) {
            throw FormError("a choice needs an \"id\"");
        }
        if (std::any_of(choices.begin(), choices.end(), [&](const Choice& c) { return c.id == choice.id; })) {
            throw FormError("the choice \"" + choice.id + "\" is there twice");
        }
        choices.push_back(std::move(choice));
    }
    return std::make_unique<ChoiceField>(std::move(choices));
}

}  // namespace

const FieldKind CHOICE_FIELD = {"choice", readChoiceField,
                                [](const Field& field) { return static_cast<const ChoiceField&>(field).first(); }};

}  // namespace xoj::form
