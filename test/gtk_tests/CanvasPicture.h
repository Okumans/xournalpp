/*
 * Xournal++
 *
 * The canvas as a picture, for tests of what it shows
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

struct Picture {
    int width = 0;
    int height = 0;
    std::vector<uint32_t> pixels;
    bool operator==(const Picture& o) const = default;
};

/// The canvas as it is shown, in device pixels
inline Picture canvasPicture(GtkWidget* w) {
    const int scale = std::max(1, gtk_widget_get_scale_factor(w));
    const int width = gtk_widget_get_width(w) * scale;
    const int height = gtk_widget_get_height(w) * scale;
    GtkSnapshot* snapshot = gtk_snapshot_new();
    gtk_snapshot_scale(snapshot, static_cast<float>(scale), static_cast<float>(scale));
    GTK_WIDGET_GET_CLASS(w)->snapshot(w, snapshot);
    GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
    GskRenderer* renderer = gsk_cairo_renderer_new();
    EXPECT_TRUE(gsk_renderer_realize_for_display(renderer, gtk_widget_get_display(w), nullptr));
    const graphene_rect_t viewport =
            GRAPHENE_RECT_INIT(0.f, 0.f, static_cast<float>(width), static_cast<float>(height));
    GdkTexture* texture = gsk_renderer_render_texture(renderer, node, &viewport);
    Picture p{width, height, std::vector<uint32_t>(static_cast<size_t>(width) * height)};
    gdk_texture_download(texture, reinterpret_cast<guchar*>(p.pixels.data()), width * 4U);
    g_object_unref(texture);
    gsk_render_node_unref(node);
    gsk_renderer_unrealize(renderer);
    g_object_unref(renderer);
    return p;
}

/// Pixels where a colour channel differs by more than the tolerance; by default more than rounding
inline size_t differingPixels(const Picture& a, const Picture& b, int tolerance = 2) {
    size_t n = 0;
    for (size_t i = 0; i < std::min(a.pixels.size(), b.pixels.size()); ++i) {
        for (int shift = 0; shift < 32; shift += 8) {
            const int ca = static_cast<int>((a.pixels[i] >> shift) & 0xffU);
            const int cb = static_cast<int>((b.pixels[i] >> shift) & 0xffU);
            if (std::abs(ca - cb) > tolerance) {
                ++n;
                break;
            }
        }
    }
    return n;
}
