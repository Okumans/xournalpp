#include <algorithm>  // for any_of, find_if
#include <utility>    // for move
#include <vector>     // for vector

#include <adwaita.h>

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
