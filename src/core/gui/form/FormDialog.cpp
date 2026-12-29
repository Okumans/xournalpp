#include "FormDialog.h"

#include <algorithm>  // for clamp
#include <utility>    // for move, exchange

#include <adwaita.h>

#include "gui/Builder.h"            // for Builder
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

namespace xoj::form {

namespace {
constexpr const char* UI_FILE = "form.ui";
constexpr const char* DATA_KEY = "xoj-form-dialog";
constexpr int WIDTH = 420;
constexpr int NARROWEST = 300;
/// Between the dialog and the edge of the window it belongs to, and for the header
constexpr int AROUND = 24;
constexpr int HEADER = 72;
}  // namespace

GtkWindow* FormDialog::open(GladeSearchpath* searchPath, GtkWindow* parent, Question question) {
    auto* self = new FormDialog(searchPath, parent, std::move(question));
    // It may be asked for by a function which runs while the pen goes up: a modal window would break into that
    self->aliveFlag.post([self]() { self->present(); });
    return self->window;
}

FormDialog::FormDialog(GladeSearchpath* searchPath, GtkWindow* parent, Question question):
        form(std::move(question.fields), question.values),
        answered(std::move(question.answered)),
        cancelled(std::move(question.cancelled)) {
    Builder builder(searchPath, UI_FILE);
    window = GTK_WINDOW(builder.get("formDialog"));
    okButton = builder.get("btOk");
    scrolled = builder.get("scrolled");

    gtk_window_set_title(window, question.title.c_str());
    if (!question.ok.empty()) {
        gtk_button_set_label(GTK_BUTTON(okButton), question.ok.c_str());
    }
    auto* group = ADW_PREFERENCES_GROUP(builder.get("fields"));
    setGroupTexts(group, "", question.description);
    form.addTo(group);
    form.setListener({[this]() { accept(); }, [this]() { fitContent(); }});

    int width = WIDTH;
    if (parent) {
        gtk_window_set_transient_for(window, parent);
        width = std::clamp(gtk_widget_get_width(GTK_WIDGET(parent)) - 2 * AROUND, NARROWEST, WIDTH);
        const int height = gtk_widget_get_height(GTK_WIDGET(parent)) - HEADER - 2 * AROUND;
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scrolled), std::max(height, NARROWEST));
    }
    gtk_window_set_default_size(window, width, -1);

    g_object_set_data(G_OBJECT(window), DATA_KEY, this);
    g_signal_connect_swapped(okButton, "clicked", G_CALLBACK(+[](FormDialog* self) { self->accept(); }), this);
    g_signal_connect(window, "close-request", G_CALLBACK(+[](GtkWindow*, gpointer d) -> gboolean {
                         static_cast<FormDialog*>(d)->onCancelled();
                         return false;
                     }),
                     this);
    g_signal_connect(window, "destroy", G_CALLBACK(+[](GtkWidget* window, gpointer d) {
                         g_object_set_data(G_OBJECT(window), DATA_KEY, nullptr);
                         delete static_cast<FormDialog*>(d);
                     }),
                     this);
}

void FormDialog::fitContent() {
    const int height = gtk_widget_get_height(GTK_WIDGET(window));
    GtkWindow* parent = gtk_window_get_transient_for(window);
    if (height <= 0) {
        return;  // Not shown yet
    }
    if (firstHeight == 0 && parent) {
        // It came up in the middle of the parent
        firstHeight = height;
        const int below = (gtk_widget_get_height(GTK_WIDGET(parent)) - height) / 2 - AROUND;
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scrolled),
                                                   gtk_widget_get_height(scrolled) + std::max(below, 0));
    }
    gtk_window_set_default_size(window, gtk_widget_get_width(GTK_WIDGET(window)), -1);
}

FormDialog* FormDialog::of(GtkWindow* window) {
    return static_cast<FormDialog*>(g_object_get_data(G_OBJECT(window), DATA_KEY));
}

void FormDialog::present() {
    form.focusFirst();
    if (!gtk_window_get_focus(window)) {
        gtk_widget_grab_focus(okButton);
    }
    gtk_window_present(window);
}

void FormDialog::accept() {
    if (!answered || !form.validate()) {
        return;
    }
    // Called from a signal of a widget in the window: gone after this
    aliveFlag.post([this, values = form.getValues(), picked = form.getPicked()]() {
        const auto done = std::exchange(answered, {});
        gtk_window_destroy(window);  // Deletes this
        done(values, picked);
    });
}

void FormDialog::onCancelled() {
    answered = {};
    if (const auto done = std::exchange(cancelled, {})) {
        Util::execInUiThread(done);
    }
}

void FormDialog::cancel(GtkWindow* window) {
    if (auto* self = of(window)) {
        self->onCancelled();
        gtk_window_destroy(window);
    }
}

void FormDialog::keep(GtkWindow* window, std::shared_ptr<void> companion) {
    if (auto* self = of(window)) {
        self->companion = std::move(companion);
    }
}

bool FormDialog::isBusy() {
    GListModel* windows = gtk_window_get_toplevels();
    for (guint n = 0; n < g_list_model_get_n_items(windows); ++n) {
        const xoj::util::GObjectSPtr<GtkWindow> window(static_cast<GtkWindow*>(g_list_model_get_item(windows, n)),
                                                       xoj::util::adopt);
        if (of(window.get()) ||
            (gtk_window_get_modal(window.get()) && gtk_widget_get_visible(GTK_WIDGET(window.get())))) {
            return true;
        }
    }
    return false;
}

}  // namespace xoj::form
