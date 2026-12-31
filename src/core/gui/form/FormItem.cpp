#include "FormItem.h"

#include <utility>  // for move

#include "util/GtkUtil.h"  // for announce

#include "Field.h"
#include "FieldRow.h"

namespace xoj::form {

namespace {
/// A message moves the rows below it. Not between the press and the release of the click with which the field was left
constexpr guint CHECK_DELAY_MS = 250;
}  // namespace

FormItem::FormItem(FormField given, std::unique_ptr<FieldRow> givenRow, FieldMemory& memory,
                   std::function<json::Object()> values, Listener givenListener):
        spec(std::move(given)),
        row(std::move(givenRow)),
        memory(memory),
        values(std::move(values)),
        listener(std::move(givenListener)),
        message(gtk_label_new(nullptr), xoj::util::adopt),
        holder(message.get()) {
    auto* label = GTK_LABEL(message.get());
    gtk_label_set_wrap(label, true);
    gtk_label_set_wrap_mode(label, PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(label, 0);
    gtk_widget_add_css_class(message.get(), "error");
    gtk_widget_set_visible(holder, false);
    row->setListener({[this]() { userChanged(); }, [this]() { left(); },
                      [this]() {
                          if (listener.submitted) {
                              listener.submitted();
                          }
                      },
                      listener.takesEnter});
    showMemory();
}

FormItem::~FormItem() {
    // The row may be held by others a little longer
    row->setListener({});
}

void FormItem::setMessageHolder(GtkWidget* widget) {
    gtk_widget_set_visible(widget, gtk_widget_get_visible(holder));
    gtk_widget_set_visible(message.get(), true);
    holder = widget;
}

std::string FormItem::refusal(const json::Object& all) const {
    const json::Value& value = row->getValue();
    std::string text = spec.field->refusal(value);
    if (text.empty() && spec.check) {
        text = spec.check(value, all);
    }
    return text;
}

void FormItem::userChanged() {
    const std::string& own = row->getOwnRefusal();
    if (!own.empty()) {
        show(own, true);
        return;  // The value is still the old one
    }
    memory.typed();
    if (!memory.isStrict()) {
        show("", false);
    }
    if (listener.changed) {
        listener.changed();
    }
}

void FormItem::recheck(const json::Object& all) {
    if (memory.isStrict()) {
        show(refusal(all), false);
    }
}

void FormItem::left() {
    if (listener.left) {
        listener.left();
    }
    if (!memory.isTouched() || memory.isStrict()) {
        return;
    }
    pendingCheck = g_timeout_add(
            CHECK_DELAY_MS,
            +[](gpointer d) -> gboolean {
                auto* self = static_cast<FormItem*>(d);
                self->pendingCheck.consume();
                if (self->row->getOwnRefusal().empty()) {
                    self->show(self->refusal(self->values()), true);
                }
                return G_SOURCE_REMOVE;
            },
            this);
}

void FormItem::show(const std::string& text, bool announce) {
    memory.checked(text, !text.empty() && row->getOwnRefusal().empty());
    present(memory.getMessage(), announce);
}

void FormItem::present(const std::string& text, bool announce) {
    const bool wasShown = gtk_widget_get_visible(holder);
    if (text.empty() && !wasShown) {
        return;
    }
    if (!text.empty()) {
        gtk_label_set_text(GTK_LABEL(message.get()), text.c_str());
    }
    gtk_widget_set_visible(holder, !text.empty());
    row->markRefused(text.empty() ? nullptr : message.get());
    if (announce && !text.empty()) {
        xoj::util::gtk::announce(row->getWidget(), text.c_str());
    }
    if (listener.layoutChanged) {
        listener.layoutChanged();
    }
}

/// The focus brings the field into view, but not what is below it. The new row has no place before the next frame
void FormItem::scrollToMessage() {
    gtk_widget_add_tick_callback(
            holder,
            +[](GtkWidget* widget, GdkFrameClock*, gpointer frames) -> gboolean {
                auto* left = static_cast<int*>(frames);
                if (--*left > 0) {
                    return G_SOURCE_CONTINUE;
                }
                if (GtkWidget* viewport = gtk_widget_get_ancestor(widget, GTK_TYPE_VIEWPORT)) {
                    gtk_viewport_scroll_to(GTK_VIEWPORT(viewport), widget, nullptr);
                }
                return G_SOURCE_REMOVE;
            },
            new int(2), +[](gpointer frames) { delete static_cast<int*>(frames); });
}

bool FormItem::validate(const json::Object& all) {
    pendingCheck.cancel();
    const std::string text = refusal(all);
    show(text, false);
    return text.empty();
}

void FormItem::goTo() {
    row->focus();
    scrollToMessage();
    xoj::util::gtk::announce(row->getWidget(), memory.getMessage().c_str());
}

}  // namespace xoj::form
