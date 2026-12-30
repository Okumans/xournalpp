#include "Form.h"

#include <utility>  // for move

#include "util/raii/CStringWrapper.h"  // for OwnedCString

#include "Field.h"
#include "FieldRow.h"
#include "FormItem.h"

namespace xoj::form {

struct Form::Item {
    FieldMemory memory;
    std::unique_ptr<FormItem> field;
    GtkWidget* messageRow = nullptr;  ///< Below the row
    xoj::util::GObjectSPtr<GtkWidget> messageHolder;
};

Form::Form(std::vector<FormField> fields, const json::Object& values) {
    items.reserve(fields.size());
    for (FormField& field: fields) {
        auto item = std::make_unique<Item>();
        std::unique_ptr<FieldRow> row = field.field->makeRow();
        row->show(field.field->effective(find(values, field.field->getId())));
        item->field = std::make_unique<FormItem>(std::move(field), std::move(row), item->memory,
                                                 [this]() { return collect(); },
                                                 FormItem::Listener{[this]() { onChanged(); },
                                                                    [this]() {
                                                                        if (listener.submitted) {
                                                                            listener.submitted();
                                                                        }
                                                                    },
                                                                    [this]() {
                                                                        if (listener.layoutChanged) {
                                                                            listener.layoutChanged();
                                                                        }
                                                                    }});

        GtkWidget* message = item->field->getMessage();
        gtk_widget_set_margin_start(message, 12);
        gtk_widget_set_margin_end(message, 12);
        gtk_widget_set_margin_top(message, 8);
        gtk_widget_set_margin_bottom(message, 8);
        item->messageRow = adw_preferences_row_new();
        item->messageHolder.reset(item->messageRow, xoj::util::refsink);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(item->messageRow), message);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(item->messageRow), false);
        gtk_widget_set_focusable(item->messageRow, false);
        item->field->setMessageHolder(item->messageRow);
        items.push_back(std::move(item));
    }
}

Form::~Form() = default;

void Form::addTo(AdwPreferencesGroup* group) {
    for (const auto& item: items) {
        adw_preferences_group_add(group, item->field->getRow().getWidget());
        adw_preferences_group_add(group, item->messageRow);
    }
}

json::Object Form::collect() const {
    json::Object values;
    values.reserve(items.size());
    for (const auto& item: items) {
        values.push_back({item->field->getSpec().field->getId(), item->field->getRow().getValue()});
    }
    return values;
}

json::Object Form::getValues() {
    for (const auto& item: items) {
        item->field->getRow().commit();
    }
    return collect();
}

std::vector<PickedFile> Form::getPicked() const {
    std::vector<PickedFile> files;
    for (const auto& item: items) {
        if (const PickedFile* picked = item->field->getRow().getPicked()) {
            files.push_back(*picked);
        }
    }
    return files;
}

void Form::onChanged() {
    const json::Object values = collect();
    // Another field may be the reason why one is refused
    for (const auto& item: items) {
        item->field->recheck(values);
    }
}

bool Form::validate() {
    const json::Object values = getValues();
    FormItem* first = nullptr;
    for (const auto& item: items) {
        if (!item->field->validate(values) && !first) {
            first = item->field.get();
        }
    }
    if (first) {
        first->goTo();
    }
    return !first;
}

void Form::focusFirst() {
    if (!items.empty()) {
        items.front()->field->getRow().focus();
    }
}

std::vector<Form::Change> Form::takeChanges() {
    const json::Object values = getValues();
    std::vector<Change> changes;
    for (const auto& item: items) {
        if (std::exchange(item->memory.touched, false)) {
            const FieldRow& row = item->field->getRow();
            const PickedFile* picked = row.getPicked();
            changes.push_back({*item->field->getSpec().field, row.getValue(), item->field->refusal(values),
                               picked ? std::optional(*picked) : std::nullopt});
        }
    }
    return changes;
}

void Form::showStored(const std::string& id, const json::Value* stored) {
    for (const auto& item: items) {
        const Field& field = *item->field->getSpec().field;
        if (field.getId() == id && !item->memory.touched) {
            item->field->getRow().show(field.effective(stored));
        }
    }
}

void setGroupTexts(AdwPreferencesGroup* group, const std::string& title, const std::string& description) {
    const auto escape = [](const std::string& text) {
        return xoj::util::OwnedCString::assumeOwnership(g_markup_escape_text(text.c_str(), -1));
    };
    adw_preferences_group_set_title(group, escape(title).get());
    adw_preferences_group_set_description(group, escape(description).get());
}

}  // namespace xoj::form
