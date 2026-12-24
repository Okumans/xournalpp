#include "PageFrame.h"

#include <graphene.h>  // for GRAPHENE_RECT_INIT

#include "Shadow.h"

void PageFrame::draw(cairo_t* cr, int left, int top, int width, int height) const {
    // The shadow is that of the page together with its frame
    const int margin = this->color ? WIDTH : 0;
    if (this->shadow) {
        Shadow::drawShadow(cr, left - margin, top - margin, width + 2 * margin, height + 2 * margin, this->scale);
    }
    if (this->color) {
        Util::cairo_set_source_rgbi(cr, *this->color);
        cairo_set_line_width(cr, WIDTH);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_SQUARE);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);

        cairo_rectangle(cr, left - WIDTH / 2.0, top - WIDTH / 2.0, width + WIDTH, height + WIDTH);
        cairo_stroke(cr);
    }
}

void PageFrame::drawNodes(GtkSnapshot* snapshot, double left, double top, int width, int height) const {
    const int margin = this->color ? WIDTH : 0;
    if (this->shadow) {
        Shadow::drawShadowNodes(snapshot, left - margin, top - margin, width + 2 * margin, height + 2 * margin,
                                this->scale);
    }
    if (this->color) {
        GskRoundedRect outline;
        const auto borderRect =
                GRAPHENE_RECT_INIT(static_cast<float>(left - WIDTH), static_cast<float>(top - WIDTH),
                                   static_cast<float>(width + 2 * WIDTH), static_cast<float>(height + 2 * WIDTH));
        gsk_rounded_rect_init_from_rect(&outline, &borderRect, 0.f);
        const float widths[4] = {WIDTH, WIDTH, WIDTH, WIDTH};
        const GdkRGBA rgba = Util::rgb_to_GdkRGBA(*this->color);
        const GdkRGBA colors[4] = {rgba, rgba, rgba, rgba};
        gtk_snapshot_append_border(snapshot, &outline, widths, colors);
    }
}
