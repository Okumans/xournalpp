#include "Form.h"

#include <utility>  // for move

#include "util/raii/CStringWrapper.h"  // for OwnedCString

#include "Field.h"
#include "FieldRow.h"

namespace xoj::form {

namespace {
/// A message moves the rows below it. Not between the press and the release of the click with which the field was left
constexpr guint CHECK_DELAY_MS = 250;
}  // namespace

struct Form::Item {
    FormField spec;
    std::unique_ptr<FieldRow> row;
    GtkWidget* messageRow = nullptr;  ///< Below the row. Alive as long as `messageLabel`
    xoj::util::GObjectSPtr<GtkWidget> messageHolder;
    GtkWidget* messageLabel = nullptr;
    bool touched = false;  ///< by the user
    bool refused = false;  ///< and shown so
    bool strict = false;   ///< It was refused once: asked again with each change
    Form* form = nullptr;
    xoj::util::GSourceURef pendingCheck;
};

Form::Form(std::vector<FormField> fields, const json::Object& values) {
    items.reserve(fields.size());
    for (FormField& field: fields) {
        auto item = std::make_unique<Item>();
        item->form = this;
        item->row = field.field->makeRow();
        item->row->show(field.field->effective(find(values, field.field->getId())));
        item->spec = std::move(field);
        item->row->setListener({[this, i = item.get()]() { onChanged(*i); }, [this, i = item.get()]() { onLeft(*i); },
                                [this]() {
                                    if (listener.submitted) {
                                        listener.submitted();
                                    }
                                }});

        item->messageLabel = gtk_label_new(nullptr);
        auto* label = GTK_LABEL(item->messageLabel);
        gtk_label_set_wrap(label, true);
        gtk_label_set_wrap_mode(label, PANGO_WRAP_WORD_CHAR);
        gtk_label_set_xalign(label, 0);
        gtk_widget_set_margin_start(item->messageLabel, 12);
        gtk_widget_set_margin_end(item->messageLabel, 12);
        gtk_widget_set_margin_top(item->messageLabel, 8);
        gtk_widget_set_margin_bottom(item->messageLabel, 8);
        gtk_widget_add_css_class(item->messageLabel, "error");
        item->messageRow = adw_preferences_row_new();
        item->messageHolder.reset(item->messageRow, xoj::util::refsink);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(item->messageRow), item->messageLabel);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(item->messageRow), false);
        gtk_widget_set_focusable(item->messageRow, false);
        gtk_widget_set_visible(item->messageRow, false);
        items.push_back(std::move(item));
    }
}

Form::~Form() = default;

void Form::addTo(AdwPreferencesGroup* group) {
    for (const auto& item: items) {
        adw_preferences_group_add(group, item->row->getWidget());
        adw_preferences_group_add(group, item->messageRow);
    }
}

json::Object Form::collect() const {
    json::Object values;
    values.reserve(items.size());
    for (const auto& item: items) {
        values.push_back({item->spec.field->getId(), item->row->getValue()});
    }
    return values;
}

json::Object Form::getValues() {
    for (const auto& item: items) {
        item->row->commit();
    }
    return collect();
}

std::vector<PickedFile> Form::getPicked() const {
    std::vector<PickedFile> files;
    for (const auto& item: items) {
        if (const PickedFile* picked = item->row->getPicked()) {
            files.push_back(*picked);
        }
    }
    return files;
}

std::string Form::refusalOf(const Item& item, const json::Object& values) const {
    const json::Value& value = item.row->getValue();
    std::string refusal = item.spec.field->refusal(value);
    if (refusal.empty() && item.spec.check) {
        refusal = item.spec.check(value, values);
    }
    return refusal;
}

void Form::onChanged(Item& changed) {
    const std::string& own = changed.row->getOwnRefusal();
    if (!own.empty()) {
        showMessage(changed, own, true);
        return;  // The value is still the old one
    }
    changed.touched = true;
    const json::Object values = collect();
    if (!changed.strict) {
        showMessage(changed, "", false);
    }
    // Another field may be the reason why one is refused
    for (const auto& item: items) {
        if (item->strict) {
            showMessage(*item, refusalOf(*item, values), false);
        }
    }
}

void Form::onLeft(Item& item) {
    if (!item.touched || item.strict) {
        return;
    }
    item.pendingCheck = g_timeout_add(
            CHECK_DELAY_MS,
            +[](gpointer d) -> gboolean {
                auto* item = static_cast<Item*>(d);
                item->pendingCheck.consume();
                if (item->row->getOwnRefusal().empty()) {
                    item->form->showMessage(*item, item->form->refusalOf(*item, item->form->collect()), true);
                }
                return G_SOURCE_REMOVE;
            },
            &item);
}

void Form::showMessage(Item& item, const std::string& text, bool announce) {
    item.refused = !text.empty() && item.row->getOwnRefusal().empty();
    item.strict = item.strict || item.refused;
    const bool wasShown = gtk_widget_get_visible(item.messageRow);
    if (text.empty() && !wasShown) {
        return;
    }
    if (!text.empty()) {
        gtk_label_set_text(GTK_LABEL(item.messageLabel), text.c_str());
    }
    gtk_widget_set_visible(item.messageRow, !text.empty());
    item.row->markRefused(text.empty() ? nullptr : item.messageLabel);
    if (announce && !text.empty()) {
        gtk_accessible_announce(GTK_ACCESSIBLE(item.row->getWidget()), text.c_str(),
                                GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
    }
    if (listener.layoutChanged) {
        listener.layoutChanged();
    }
}

/// The focus brings the field into view, but not what is below it. The new row has no place before the next frame
void Form::scrollToMessage(Item& item) {
    gtk_widget_add_tick_callback(
            item.messageRow,
            +[](GtkWidget* row, GdkFrameClock*, gpointer frames) -> gboolean {
                auto* left = static_cast<int*>(frames);
                if (--*left > 0) {
                    return G_SOURCE_CONTINUE;
                }
                if (GtkWidget* viewport = gtk_widget_get_ancestor(row, GTK_TYPE_VIEWPORT)) {
                    gtk_viewport_scroll_to(GTK_VIEWPORT(viewport), row, nullptr);
                }
                return G_SOURCE_REMOVE;
            },
            new int(2), +[](gpointer frames) { delete static_cast<int*>(frames); });
}

bool Form::validate() {
    const json::Object values = getValues();
    Item* first = nullptr;
    for (const auto& item: items) {
        item->pendingCheck.cancel();
        const std::string refusal = refusalOf(*item, values);
        showMessage(*item, refusal, false);
        if (!refusal.empty() && !first) {
            first = item.get();
        }
    }
    if (first) {
        first->row->focus();
        scrollToMessage(*first);
        gtk_accessible_announce(GTK_ACCESSIBLE(first->row->getWidget()),
                                gtk_label_get_text(GTK_LABEL(first->messageLabel)),
                                GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
    }
    return !first;
}

void Form::focusFirst() {
    if (!items.empty()) {
        items.front()->row->focus();
    }
}

std::vector<Form::Change> Form::takeChanges() {
    const json::Object values = getValues();
    std::vector<Change> changes;
    for (const auto& item: items) {
        if (std::exchange(item->touched, false)) {
            const PickedFile* picked = item->row->getPicked();
            changes.push_back({*item->spec.field, item->row->getValue(), refusalOf(*item, values),
                               picked ? std::optional(*picked) : std::nullopt});
        }
    }
    return changes;
}

void Form::showStored(const std::string& id, const json::Value* stored) {
    for (const auto& item: items) {
        if (item->spec.field->getId() == id && !item->touched) {
            item->row->show(item->spec.field->effective(stored));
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
