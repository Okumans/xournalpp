#include "LinkEditor.h"

#include <algorithm>     // for clamp
#include <cstdint>       // for int64_t
#include <shared_mutex>  // for shared_lock
#include <string>        // for string
#include <utility>       // for move, exchange

#include "model/Document.h"          // for Document
#include "util/GtkUtil.h"            // for setAccessibleLabel
#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/i18n.h"               // for _, _F, FS

namespace xoj {

namespace {
/// Remembers the kind of the target that is written to it
class Reader final: public LinkWriter {
public:
    explicit Reader(const LinkTarget& target, const PageNumbers& pages) { target.write(*this, pages); }
    void writeUrl(const std::string& u) override { url = u; }
    void writePage(size_t number) override { page = number; }

    std::optional<std::string> url;
    std::optional<size_t> page;
};

class AddressForm final: public LinkTargetForm {
public:
    AddressForm(): entry(gtk_entry_new()) {
        gtk_widget_set_name(entry, "linkEditorAddress");
        gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "https://example.org");
        gtk_entry_set_input_purpose(GTK_ENTRY(entry), GTK_INPUT_PURPOSE_URL);
        gtk_editable_set_width_chars(GTK_EDITABLE(entry), 32);
        gtk_widget_set_hexpand(entry, true);
        util::gtk::setAccessibleLabel(entry, getTitle());
        g_signal_connect_swapped(entry, "changed",
                                 G_CALLBACK(+[](AddressForm* self) { self->onChanged ? self->onChanged() : void(); }),
                                 this);
        g_signal_connect_swapped(entry, "activate",
                                 G_CALLBACK(+[](AddressForm* self) { self->onActivate ? self->onActivate() : void(); }),
                                 this);
    }

    const char* getTitle() const override { return _("Web Address"); }
    GtkWidget* getWidget() const override { return entry; }
    GtkWidget* getFocusWidget() const override { return entry; }
    void reset(const Document&, size_t) override { gtk_editable_set_text(GTK_EDITABLE(entry), ""); }
    bool show(const LinkTarget& target, const Document& doc) override {
        const Reader reader(target, doc);
        if (!reader.url) {
            return false;
        }
        gtk_editable_set_text(GTK_EDITABLE(entry), reader.url->c_str());
        return true;
    }
    LinkTargetPtr getTarget(const Document& doc) const override {
        return linkFromAddress(completeAddress(gtk_editable_get_text(GTK_EDITABLE(entry))), doc);
    }

private:
    GtkWidget* entry;
};

class PageForm final: public LinkTargetForm {
public:
    PageForm(): box(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6)), spin(gtk_spin_button_new_with_range(1, 1, 1)) {
        gtk_widget_set_name(spin, "linkEditorPage");
        gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(spin), true);
        gtk_spin_button_set_activates_default(GTK_SPIN_BUTTON(spin), false);
        util::gtk::setAccessibleLabel(spin, _("Page number"));
        total = gtk_label_new("");
        gtk_widget_add_css_class(total, "dim-label");
        gtk_box_append(GTK_BOX(box), spin);
        gtk_box_append(GTK_BOX(box), total);
        g_signal_connect_swapped(spin, "value-changed",
                                 G_CALLBACK(+[](PageForm* self) { self->onChanged ? self->onChanged() : void(); }),
                                 this);
        // Enter is handled by the text field inside the spin button, which never gets to its own "activate"
        g_signal_connect_swapped(gtk_editable_get_delegate(GTK_EDITABLE(spin)), "activate",
                                 G_CALLBACK(+[](PageForm* self) { self->onActivate ? self->onActivate() : void(); }),
                                 this);
    }

    const char* getTitle() const override { return _("Page"); }
    GtkWidget* getWidget() const override { return box; }
    GtkWidget* getFocusWidget() const override { return spin; }
    void reset(const Document& doc, size_t currentPage) override {
        const auto count = static_cast<int64_t>(doc.getPageCount());
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(spin), 1, static_cast<double>(count));
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), static_cast<double>(currentPage + 1));
        // TRANSLATORS: after the number of a page: [5] of 12
        gtk_label_set_text(GTK_LABEL(total), FS(_F("of {1}") % count).c_str());
    }
    bool show(const LinkTarget& target, const Document& doc) override {
        const Reader reader(target, doc);
        if (!reader.page) {
            return false;
        }
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), static_cast<double>(*reader.page + 1));
        return true;
    }
    LinkTargetPtr getTarget(const Document& doc) const override {
        gtk_spin_button_update(GTK_SPIN_BUTTON(spin));  // what was typed and not yet confirmed
        const auto number = static_cast<size_t>(gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(spin)));
        const auto page = doc.pageAt(number - 1);
        return page ? std::make_shared<PageTarget>(*page) : nullptr;
    }

private:
    GtkWidget* box;
    GtkWidget* spin;
    GtkWidget* total;
};

GtkWidget* newButton(GtkWidget* box, const char* label, const char* name) {
    GtkWidget* button = gtk_button_new_with_mnemonic(label);
    gtk_widget_set_name(button, name);
    gtk_box_append(GTK_BOX(box), button);
    return button;
}
}  // namespace

LinkEditor::LinkEditor(GtkWidget* parent, Document* doc, std::function<void()> focusParent):
        doc(doc), focusParent(std::move(focusParent)), popover(GTK_POPOVER(gtk_popover_new()), xoj::util::adopt) {
    forms.push_back(std::make_unique<AddressForm>());
    forms.push_back(std::make_unique<PageForm>());

    gtk_widget_set_name(GTK_WIDGET(popover.get()), "linkEditor");
    util::gtk::setAccessibleLabel(GTK_WIDGET(popover.get()), _("Link"));
    GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    for (auto* setMargin: {gtk_widget_set_margin_top, gtk_widget_set_margin_bottom, gtk_widget_set_margin_start,
                           gtk_widget_set_margin_end}) {
        setMargin(content, 6);
    }

    GtkWidget* kinds = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(kinds, "linked");
    gtk_box_set_homogeneous(GTK_BOX(kinds), true);
    gtk_box_append(GTK_BOX(content), kinds);

    stack = GTK_STACK(gtk_stack_new());
    gtk_stack_set_hhomogeneous(stack, true);
    for (size_t i = 0; i < forms.size(); ++i) {
        gtk_stack_add_child(stack, forms[i]->getWidget());
        GtkWidget* button = gtk_toggle_button_new_with_label(forms[i]->getTitle());
        if (!formButtons.empty()) {
            gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(button), formButtons.front());
        }
        formButtons.push_back(GTK_TOGGLE_BUTTON(button));
        gtk_box_append(GTK_BOX(kinds), button);
        g_signal_connect_swapped(button, "toggled", G_CALLBACK(+[](LinkEditor* self, GtkToggleButton* toggled) {
                                     for (size_t n = 0; n < self->formButtons.size(); ++n) {
                                         if (self->formButtons[n] == toggled && gtk_toggle_button_get_active(toggled)) {
                                             self->selectForm(n);
                                         }
                                     }
                                 }),
                                 this);
        forms[i]->onChanged = [this]() { updateButtons(); };
        forms[i]->onActivate = [this]() { applyTarget(); };
    }
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(stack));

    mixedNote = gtk_label_new(nullptr);
    gtk_widget_add_css_class(mixedNote, "dim-label");
    gtk_widget_add_css_class(mixedNote, "caption");
    gtk_label_set_xalign(GTK_LABEL(mixedNote), 0);
    gtk_box_append(GTK_BOX(content), mixedNote);

    GtkWidget* buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(content), buttons);
    removeButton = newButton(buttons, _("_Remove Link"), "linkEditorRemove");
    GtkWidget* space = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(space, true);
    gtk_box_append(GTK_BOX(buttons), space);
    openButton = newButton(buttons, _("_Open"), "linkEditorOpen");
    applyButton = newButton(buttons, _("_Apply"), "linkEditorApply");
    gtk_widget_add_css_class(applyButton, "suggested-action");

    g_signal_connect_swapped(removeButton, "clicked", G_CALLBACK(+[](LinkEditor* self) {
                                 const auto apply = std::move(self->request.apply);
                                 self->close();
                                 if (apply) {
                                     apply(nullptr);
                                 }
                             }),
                             this);
    g_signal_connect_swapped(openButton, "clicked", G_CALLBACK(+[](LinkEditor* self) {
                                 const auto target = self->getTarget();
                                 const auto open = std::move(self->request.open);
                                 self->close();
                                 if (target && open) {
                                     open(*target);
                                 }
                             }),
                             this);
    g_signal_connect_swapped(applyButton, "clicked", G_CALLBACK(+[](LinkEditor* self) { self->applyTarget(); }), this);

    gtk_popover_set_child(popover.get(), content);
    gtk_widget_set_parent(GTK_WIDGET(popover.get()), parent);
    // Whatever closes it (Escape, a click elsewhere): the keys belong to the canvas again
    g_signal_connect_swapped(popover.get(), "closed", G_CALLBACK(+[](LinkEditor* self) {
                                 self->request = {};
                                 if (self->focusParent) {
                                     self->focusParent();
                                 }
                             }),
                             this);
}

LinkEditor::~LinkEditor() {
    g_signal_handlers_disconnect_by_data(popover.get(), this);
    if (gtk_widget_get_parent(GTK_WIDGET(popover.get()))) {
        gtk_widget_unparent(GTK_WIDGET(popover.get()));
    }
}

void LinkEditor::edit(const GdkRectangle& pointingTo, Request newRequest) {
    close();
    this->request = std::move(newRequest);

    size_t shown = 0;
    const bool mixed = !this->request.current;
    const LinkTargetPtr target = this->request.current.value_or(LinkTargetPtr{});
    {
        this->loading = true;
        std::shared_lock lock(*this->doc);
        for (size_t i = 0; i < forms.size(); ++i) {
            forms[i]->reset(*this->doc, this->request.currentPage);
            if (target && forms[i]->show(*target, *this->doc)) {
                shown = i;
            }
        }
        this->loading = false;
    }
    gtk_label_set_text(GTK_LABEL(mixedNote), this->request.mixedNote);
    gtk_widget_set_visible(mixedNote, mixed);
    gtk_widget_set_visible(removeButton, mixed || target);
    gtk_toggle_button_set_active(formButtons[shown], true);
    selectForm(shown);

    gtk_popover_set_pointing_to(popover.get(), &pointingTo);
    gtk_popover_popup(popover.get());
    gtk_widget_grab_focus(forms[shown]->getFocusWidget());
}

void LinkEditor::close() { gtk_popover_popdown(popover.get()); }

void LinkEditor::selectForm(size_t index) {
    this->selectedForm = index;
    gtk_stack_set_visible_child(stack, forms[index]->getWidget());
    if (gtk_widget_get_mapped(GTK_WIDGET(popover.get()))) {
        gtk_widget_grab_focus(forms[index]->getFocusWidget());
    }
    updateButtons();
}

auto LinkEditor::getTarget() -> LinkTargetPtr {
    // Reading a form can make it take over what was typed, and say that it has changed
    const bool wasLoading = std::exchange(this->loading, true);
    std::shared_lock lock(*this->doc);
    auto target = forms[this->selectedForm]->getTarget(*this->doc);
    this->loading = wasLoading;
    return target;
}

void LinkEditor::updateButtons() {
    if (this->loading) {
        return;  // under the document lock
    }
    const bool valid = getTarget() != nullptr;
    gtk_widget_set_sensitive(openButton, valid);
    gtk_widget_set_sensitive(applyButton, valid);
}

void LinkEditor::applyTarget() {
    if (auto target = getTarget()) {
        const auto apply = std::move(this->request.apply);
        close();
        if (apply) {
            apply(std::move(target));
        }
    }
}

}  // namespace xoj
