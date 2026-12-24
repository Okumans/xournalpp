#include "FormatDialog.h"

#include <algorithm>  // for min, max
#include <cmath>      // for round
#include <utility>    // for move

#include <adwaita.h>  // for adw_preferences_page_add

#include "model/PageTransform.h"  // for PageSize

class GladeSearchpath;

constexpr auto UI_FILE = "pageFormat.ui";
constexpr auto UI_DIALOG_NAME = "pageFormatDialog";

using namespace xoj::popup;

FormatDialog::FormatDialog(GladeSearchpath* gladeSearchPath, Settings* settings, double width, double height,
                           std::function<void(double, double)> callback):
        builder(gladeSearchPath, UI_FILE),
        pane(gladeSearchPath, settings, {width, height},
             [this] {
                 gtk_label_set_text(GTK_LABEL(builder.get("lbPageSummary")),
                                    pane.describe(pane.getModel().getSize()).c_str());
                 gtk_widget_queue_draw(builder.get("pagePreview"));
             }),
        window(GTK_WINDOW(builder.get(UI_DIALOG_NAME))),
        callbackFun(std::move(callback)) {
    auto* content = ADW_PREFERENCES_PAGE(builder.get("pageFormatContent"));
    adw_preferences_page_add(content, pane.getPaperGroup());
    adw_preferences_page_add(content, pane.getSizeGroup());
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(builder.get("pagePreview")), drawPreview, this, nullptr);
    pane.refresh();

    GtkWidget* okButton = builder.get("btOk");
    g_signal_connect_swapped(okButton, "clicked", G_CALLBACK(+[](FormatDialog* self) {
                                 self->pane.commit();
                                 const auto size = self->pane.getModel().getSize();
                                 self->callbackFun(size.width, size.height);
                                 gtk_window_close(self->window.get());
                             }),
                             this);
    pane.activateOnEnter(okButton);
    gtk_window_set_focus(window.get(), pane.getInitialFocus());
}

void FormatDialog::drawPreview(GtkDrawingArea* area, cairo_t* cr, int w, int h, gpointer data) {
    const auto [width, height] = static_cast<FormatDialog*>(data)->pane.getModel().getSize();
    // Fit the page into the area, leaving room for the border
    const double margin = 4;
    double s = std::min((w - 2 * margin) / width, (h - 2 * margin) / height);
    double pw = std::max(1.0, std::round(width * s));
    double ph = std::max(1.0, std::round(height * s));
    double x = std::round((w - pw) / 2);
    double y = std::round((h - ph) / 2);

    GdkRGBA fg;
    gtk_widget_get_color(GTK_WIDGET(area), &fg);
    // Soft shadow, white paper, thin outline
    cairo_set_source_rgba(cr, 0, 0, 0, 0.18);
    cairo_rectangle(cr, x + 1, y + 2, pw, ph);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_rectangle(cr, x, y, pw, ph);
    cairo_fill(cr);
    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.35);
    cairo_set_line_width(cr, 1);
    cairo_rectangle(cr, x + 0.5, y + 0.5, pw - 1, ph - 1);
    cairo_stroke(cr);
}
