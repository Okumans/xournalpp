#include "DialogButtons.h"

#include <memory>  // for unique_ptr

#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

namespace xoj::gui {
namespace {

/// What the answer needs, until it has run
struct Question {
    xoj::util::GObjectSPtr<GtkWidget> button;
    xoj::util::GObjectSPtr<GCancellable> cancellable;
    gulong rootHandler;
};

GtkWindow* windowOf(GtkWidget* widget) {
    GtkRoot* root = gtk_widget_get_root(widget);
    return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : nullptr;
}

/// The button which is pressed, inside of the dialog button. None after dispose
void setPressable(GtkWidget* button, bool pressable) {
    if (GtkWidget* inner = gtk_widget_get_first_child(button)) {
        gtk_widget_set_sensitive(inner, pressable);
    }
}

Question* newQuestion(GtkWidget* button) {
    auto* question = new Question{xoj::util::GObjectSPtr<GtkWidget>(button, xoj::util::ref),
                                  xoj::util::GObjectSPtr<GCancellable>(g_cancellable_new(), xoj::util::adopt), 0};
    question->rootHandler =
            g_signal_connect(button, "notify::root", G_CALLBACK(+[](GtkWidget* w, GParamSpec*, gpointer cancellable) {
                                 if (!gtk_widget_get_root(w)) {
                                     g_cancellable_cancel(G_CANCELLABLE(cancellable));
                                 }
                             }),
                             question->cancellable.get());
    setPressable(button, false);
    return question;
}

/// Ends what newQuestion() began, after the answer
void answered(Question& question) {
    g_signal_handler_disconnect(question.button.get(), question.rootHandler);
    setPressable(question.button.get(), true);
}

/// GTK's handler of the click takes the dialog button as its data, and `ask` takes its place
void replaceClick(GtkWidget* button, void (*ask)(GtkWidget*)) {
    GtkWidget* inner = gtk_widget_get_first_child(button);
    if (!inner || !GTK_IS_BUTTON(inner) ||
        g_signal_handlers_disconnect_matched(inner, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, button) != 1) {
        g_warning("%s is made another way than expected: it stays as GTK has it", G_OBJECT_TYPE_NAME(button));
        return;
    }
    g_signal_connect_swapped(inner, "clicked", G_CALLBACK(ask), button);
}

void askForColor(GtkWidget* widget) {
    auto* button = GTK_COLOR_DIALOG_BUTTON(widget);
    Question* question = newQuestion(widget);
    gtk_color_dialog_choose_rgba(
            gtk_color_dialog_button_get_dialog(button), windowOf(widget), gtk_color_dialog_button_get_rgba(button),
            question->cancellable.get(),
            +[](GObject* dialog, GAsyncResult* result, gpointer d) {
                const std::unique_ptr<Question> question(static_cast<Question*>(d));
                if (GdkRGBA* color = gtk_color_dialog_choose_rgba_finish(GTK_COLOR_DIALOG(dialog), result, nullptr)) {
                    gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(question->button.get()), color);
                    gdk_rgba_free(color);
                }
                answered(*question);
            },
            question);
}

void askForFont(GtkWidget* widget) {
    auto* button = GTK_FONT_DIALOG_BUTTON(widget);
    Question* question = newQuestion(widget);
    gtk_font_dialog_choose_font(
            gtk_font_dialog_button_get_dialog(button), windowOf(widget), gtk_font_dialog_button_get_font_desc(button),
            question->cancellable.get(),
            +[](GObject* dialog, GAsyncResult* result, gpointer d) {
                const std::unique_ptr<Question> question(static_cast<Question*>(d));
                if (PangoFontDescription* font =
                            gtk_font_dialog_choose_font_finish(GTK_FONT_DIALOG(dialog), result, nullptr)) {
                    gtk_font_dialog_button_set_font_desc(GTK_FONT_DIALOG_BUTTON(question->button.get()), font);
                    pango_font_description_free(font);
                }
                answered(*question);
            },
            question);
}

}  // namespace

void keepWhileAsking(GtkColorDialogButton* button) { replaceClick(GTK_WIDGET(button), &askForColor); }

void keepWhileAsking(GtkFontDialogButton* button) { replaceClick(GTK_WIDGET(button), &askForFont); }

void keepDialogButtonsWhileAsking(GtkBuilder* builder) {
    GSList* objects = gtk_builder_get_objects(builder);
    for (GSList* l = objects; l; l = l->next) {
        if (GTK_IS_COLOR_DIALOG_BUTTON(l->data)) {
            keepWhileAsking(GTK_COLOR_DIALOG_BUTTON(l->data));
        } else if (GTK_IS_FONT_DIALOG_BUTTON(l->data)) {
            keepWhileAsking(GTK_FONT_DIALOG_BUTTON(l->data));
        }
    }
    g_slist_free(objects);
}

}  // namespace xoj::gui
