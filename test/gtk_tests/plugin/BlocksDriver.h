/*
 * Xournal++
 *
 * A plugin's panel with blocks, which the test reads and uses as the user does
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <string>
#include <vector>

#include <cairo.h>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/settings/Settings.h"
#include "gui/MainWindow.h"
#include "util/raii/GObjectSPtr.h"

#include "PanelDriver.h"

#ifdef ENABLE_PLUGINS

/// The panel `p`, `set(content)`, and commands for what a test wants to do later
inline std::string withBlocks(const std::string& rest) {
    return R"LUA(
xoj = require('xoj')
function cmd(id, run) return xoj.commands.add{ id = id, label = 'Do ' .. id, run = run } end
p = xoj.panels.add{ id = 'p', label = 'Things', icon = 'view-list-symbolic' }
function set(content) p:setContent(content) end
function try(content)
    local ok, message = pcall(set, content)
    report(ok and 'ok' or message)
end
)LUA" + rest;
}

/// A block of the panel as it is on screen
struct Shown {
    std::string key;  ///< "kind id"
    int depth;        ///< Below the content
    GtkWidget* widget;
};

class PluginBlocks: public PanelTest {
protected:
    static const char* keyOf(GtkWidget* w) {
        return static_cast<const char*>(g_object_get_data(G_OBJECT(w), "xoj-block"));
    }

    /// The content itself, or nullptr
    GtkWidget* content() const {
        return findWidget(GTK_WIDGET(gtkWindow()), [](GtkWidget* w) {
            return keyOf(w) && std::string(keyOf(w)) == "column " && gtk_widget_get_mapped(w);
        });
    }
    /// In the order of the widgets
    std::vector<Shown> shownBlocks() const {
        std::vector<Shown> found;
        const std::function<void(GtkWidget*, int)> visit = [&](GtkWidget* w, int depth) {
            if (const char* key = keyOf(w)) {
                if (depth > 0) {
                    found.push_back({key, depth, w});
                }
                ++depth;
            }
            for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
                visit(c, depth);
            }
        };
        if (GtkWidget* root = content()) {
            visit(root, 0);
        }
        return found;
    }
    GtkWidget* block(const std::string& key) const {
        for (const Shown& s: shownBlocks()) {
            if (s.key == key) {
                return s.widget;
            }
        }
        return nullptr;
    }
    /// The visible label with this text
    GtkWidget* text(const std::string& wanted) const { return label(wanted); }
    /// The key controller of the view in this phase
    GtkEventController* keysOfView(GtkPropagationPhase phase) const {
        GtkEventController* found = nullptr;
        GListModel* all = gtk_widget_observe_controllers(gtk_widget_get_parent(content()));
        for (guint i = 0; i < g_list_model_get_n_items(all); ++i) {
            auto* c = static_cast<GtkEventController*>(g_list_model_get_item(all, i));
            if (GTK_IS_EVENT_CONTROLLER_KEY(c) && gtk_event_controller_get_propagation_phase(c) == phase) {
                found = c;
            }
            g_object_unref(c);
        }
        g_object_unref(all);
        EXPECT_TRUE(found);
        return found;
    }
    GtkWidget* button(const std::string& caption) const {
        return findWidget(GTK_WIDGET(gtkWindow()), [&](GtkWidget* w) {
            if (!GTK_IS_BUTTON(w) || !keyOf(w) || !gtk_widget_get_mapped(w)) {
                return false;
            }
            return findWidget(w, [&](GtkWidget* c) {
                       return GTK_IS_LABEL(c) && gtk_label_get_text(GTK_LABEL(c)) == caption;
                   }) != nullptr;
        });
    }
    /// What the widget has on the screen, as ARGB32 words, row by row
    static std::vector<guint32> pixelsOf(GtkWidget* w) {
        const int width = gtk_widget_get_width(w);
        const int height = gtk_widget_get_height(w);
        xoj::util::GObjectSPtr<GdkPaintable> paintable(gtk_widget_paintable_new(w), xoj::util::adopt);
        GtkSnapshot* snapshot = gtk_snapshot_new();
        gdk_paintable_snapshot(paintable.get(), snapshot, width, height);
        GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
        std::vector<guint32> pixels(static_cast<size_t>(width * height), 0);
        if (node) {
            const graphene_rect_t all = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(width), static_cast<float>(height));
            GdkTexture* texture =
                    gsk_renderer_render_texture(gtk_native_get_renderer(gtk_widget_get_native(w)), node, &all);
            gdk_texture_download(texture, reinterpret_cast<guchar*>(pixels.data()), static_cast<gsize>(width) * 4);
            g_object_unref(texture);
            gsk_render_node_unref(node);
        }
        return pixels;
    }
    /// A new button takes no click at once
    static void letButtonsAge() { xoj::test::runMainLoop(350); }
    void click(const std::string& caption) {
        GtkWidget* b = button(caption);
        ASSERT_TRUE(b) << caption;
        g_signal_emit_by_name(b, "clicked");
        settle();
    }
    /// Where the widget is inside of the content
    graphene_rect_t boundsOf(GtkWidget* w) const {
        graphene_rect_t bounds{};
        EXPECT_TRUE(w && gtk_widget_compute_bounds(w, content(), &bounds));
        return bounds;
    }
    std::string focusedKey() const {
        for (GtkWidget* w = gtk_window_get_focus(gtkWindow()); w; w = gtk_widget_get_parent(w)) {
            if (keyOf(w)) {
                return keyOf(w);
            }
        }
        return {};
    }
    void setWidth(int width) {
        control->getSettings()->setSidebarWidth(width);
        window->updateScrollbarSidebarPosition();
        xoj::test::runMainLoop(250);
    }
    /// The blocks and their labels stay inside of the panel
    void expectInside() {
        GtkWidget* root = content();
        ASSERT_TRUE(root);
        const float width = static_cast<float>(gtk_widget_get_width(root));
        std::function<void(GtkWidget*)> visit = [&](GtkWidget* w) {
            if ((keyOf(w) || GTK_IS_LABEL(w)) && gtk_widget_get_mapped(w)) {
                const auto b = boundsOf(w);
                EXPECT_GE(b.origin.x, -0.5F) << (keyOf(w) ? keyOf(w) : gtk_label_get_text(GTK_LABEL(w)));
                EXPECT_LE(b.origin.x + b.size.width, width + 0.5F)
                        << (keyOf(w) ? keyOf(w) : gtk_label_get_text(GTK_LABEL(w)));
            }
            for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
                visit(c);
            }
        };
        visit(root);
    }
};

#endif
