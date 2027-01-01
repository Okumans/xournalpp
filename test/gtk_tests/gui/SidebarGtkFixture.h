/*
 * Xournal++
 *
 * A main window with its sidebar on screen, and helpers to drive its widgets as GTK would drive them.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#ifdef __GLIBC__
#include <malloc.h>  // for mallopt
#endif

#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/layer/LayerController.h"
#include "control/settings/RecolorParameters.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/sidebar/BuiltInTabs.h"
#include "gui/sidebar/Sidebar.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/XojPage.h"

#include "DocumentEdit.h"
#include "WaitFor.h"
#include "filesystem.h"

namespace xoj::sidebar_test {

using xoj::test::runMainLoop;
using xoj::test::waitFor;

using namespace xoj::sidebar;  // the ids of the tabs

inline GtkWidget* findWidget(GtkWidget* root, const std::function<bool(GtkWidget*)>& matches) {
    if (matches(root)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findWidget(c, matches)) {
            return found;
        }
    }
    return nullptr;
}

inline GtkWidget* findChild(GtkWidget* parent, const std::function<bool(GtkWidget*)>& matches) {
    GtkWidget* c = gtk_widget_get_first_child(parent);
    while (c && !matches(c)) {
        c = gtk_widget_get_next_sibling(c);
    }
    return c;
}

/// Whether the sidebar has slid out. libadwaita 1.5 leaves it mapped, next to the window; newer versions unmap it.
inline bool isSidebarOut(MainWindow& window) {
    GtkWidget* sidebar = window.get("sidebar");
    GtkWidget* split = window.get("splitView");
    graphene_rect_t bounds;
    return !gtk_widget_get_mapped(sidebar) || (gtk_widget_compute_bounds(sidebar, split, &bounds) &&
                                               (bounds.origin.x + bounds.size.width <= 0 ||
                                                bounds.origin.x >= static_cast<float>(gtk_widget_get_width(split))));
}

/// The first controller of the type (and accepted by the predicate) on the widget or one of its ancestors
struct FoundController {
    GtkWidget* widget = nullptr;
    GtkEventController* controller = nullptr;
    explicit operator bool() const { return controller != nullptr; }
};
inline FoundController findController(
        GtkWidget* from, GType type,
        const std::function<bool(GtkEventController*)>& accept = [](GtkEventController*) { return true; }) {
    for (GtkWidget* w = from; w; w = gtk_widget_get_parent(w)) {
        FoundController result;
        GListModel* controllers = gtk_widget_observe_controllers(w);
        for (guint i = 0; !result && i < g_list_model_get_n_items(controllers); ++i) {
            auto* c = GTK_EVENT_CONTROLLER(g_list_model_get_item(controllers, i));
            if (G_TYPE_CHECK_INSTANCE_TYPE(c, type) && accept(c)) {
                result = {w, c};
            }
            g_object_unref(c);
        }
        g_object_unref(controllers);
        if (result) {
            return result;
        }
    }
    return {};
}

inline graphene_point_t translate(GtkWidget* from, GtkWidget* to, double x, double y) {
    graphene_point_t src{static_cast<float>(x), static_cast<float>(y)};
    graphene_point_t dst{};
    EXPECT_TRUE(gtk_widget_compute_point(from, to, &src, &dst));
    return dst;
}

inline graphene_rect_t boundsIn(GtkWidget* widget, GtkWidget* ancestor) {
    graphene_rect_t bounds{};
    EXPECT_TRUE(gtk_widget_compute_bounds(widget, ancestor, &bounds));
    return bounds;
}

inline void pressKey(GtkWidget* widget, guint key, GdkModifierType modifiers = GdkModifierType(0)) {
    const FoundController keys = findController(widget, GTK_TYPE_EVENT_CONTROLLER_KEY);
    ASSERT_TRUE(keys);
    ASSERT_EQ(keys.widget, widget);
    gboolean handled = false;
    g_signal_emit_by_name(keys.controller, "key-pressed", key, 0U, modifiers, &handled);
}

/// Fills freed memory with garbage while it lives, so that a use after free does not go unnoticed
struct PoisonFreedMemory {
#ifdef __GLIBC__
    PoisonFreedMemory() { mallopt(M_PERTURB, 0xa5); }
    ~PoisonFreedMemory() { mallopt(M_PERTURB, 0); }
#endif
};

class SidebarGtkFixture: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.SidebarGtkFixture.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));

        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        control->getSettings()->setRecolorParameters(RecolorParameters{});
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        gtk_window_set_default_size(control->getGtkWindow(), 1100, 900);
        window->show(nullptr);
        control->setShowSidebar(true);
        control->getScheduler()->start();
        runMainLoop();
        // On a busy machine the window can take longer to get its size
        ASSERT_TRUE(waitFor([this]() { return gtk_widget_get_width(window->get("splitView")) > 0; }));
    }

    void TearDown() override {
        if (control) {
            control->clearSelection();
            control->getScheduler()->stop();
            runMainLoop(30);
        }
        window.reset();
        runMainLoop(30);
        control.reset();
        if (app) {
            g_object_unref(app);
        }
    }

    Sidebar* sidebar() const { return control->getSidebar(); }

    /// Changes pages or layers as the application does: the workers may be drawing them
    template <class Change>
    void edit(Change&& change) {
        xoj::test::editDocument(*control, change);
    }

    void setWidth(int width) {
        control->getSettings()->setSidebarWidth(width);
        window->updateScrollbarSidebarPosition();
        runMainLoop(250);
    }
    void showTab(const char* tab) {
        sidebar()->selectTab(tab);
        runMainLoop();
    }

    /// Runs the main loop until `widget`'s window has finished a layout frame
    static void waitForFrame(GtkWidget* widget) {
        GdkFrameClock* clock = gtk_widget_get_frame_clock(widget);
        ASSERT_NE(clock, nullptr);
        const gint64 before = gdk_frame_clock_get_frame_counter(clock);
        gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_LAYOUT);
        ASSERT_TRUE(waitFor([&]() { return gdk_frame_clock_get_frame_counter(clock) > before; }));
    }

    GtkWidget* shown(const char* name) const {
        GtkWidget* w = findWidget(GTK_WIDGET(control->getGtkWindow()), [name](GtkWidget* c) {
            return g_strcmp0(gtk_widget_get_name(c), name) == 0 && gtk_widget_get_mapped(c);
        });
        EXPECT_NE(w, nullptr) << name;
        return w;
    }
    static GtkWidget* scrollerOf(GtkWidget* w) { return gtk_widget_get_ancestor(w, GTK_TYPE_SCROLLED_WINDOW); }

    // Pages
    GtkWidget* flowBox() const { return shown("pagesFlowBox"); }
    /// The card with the number of this page. Only a card in or near the visible part of the list needs to exist.
    GtkWidget* card(int page) const {
        const std::string number = std::to_string(page + 1);
        return findChild(flowBox(), [&](GtkWidget* c) { return numberOn(c) == number; });
    }
    /// The number below the miniature of a card
    static std::string numberOn(GtkWidget* card) {
        GtkWidget* label =
                findWidget(card, [](GtkWidget* w) { return gtk_widget_has_css_class(w, "page-number-label"); });
        return label && gtk_widget_get_child_visible(card) ? gtk_label_get_text(GTK_LABEL(label)) : "";
    }
    /// What carries the style classes of a card: "is-current", "is-selected"
    static GtkWidget* cardBox(GtkWidget* card) { return gtk_widget_get_first_child(card); }
    /// Shows the Pages tab with `count` pages, the first one being the current page
    void makePages(size_t count) {
        showTab(PAGES_TAB);
        while (control->getDocument()->getPageCount() < count) {
            control->getPageBackgroundChangeController()->insertNewPage(control->getDocument()->getPageCount(), false);
        }
        control->getScrollHandler()->jumpToPage(0);
        control->firePageSelected(size_t{0});
        runMainLoop();
    }
    std::vector<PageRef> pages() const {
        std::vector<PageRef> res;
        for (size_t i = 0; i < control->getDocument()->getPageCount(); ++i) {
            res.push_back(control->getDocument()->getPage(i));
        }
        return res;
    }

    // Layers
    LayerController* layers() const { return control->getLayerController(); }
    GtkWidget* listBox() const { return shown("layersListBox"); }
    GtkWidget* row(int i) const { return GTK_WIDGET(gtk_list_box_get_row_at_index(GTK_LIST_BOX(listBox()), i)); }
    /// Shows the Layers tab with layers named after the letters, from the bottom. The top one is the current one.
    void makeLayers(const std::string& names) {
        showTab(LAYERS_TAB);
        while (layers()->getCurrentPage()->getLayerCount() < names.size()) {
            layers()->addNewLayer(false);
        }
        for (size_t i = 0; i < names.size(); ++i) {
            layers()->getCurrentPage()->getLayers()[i]->setName(
                    xoj::test::writeTo(*layers()->getCurrentPage()->getLayers()[i]), std::string(1, names[i]));
        }
        layers()->fireRebuildLayerMenu();
        runMainLoop();
    }
    std::string layerOrder() const {
        std::string res;
        for (const Layer* l: layers()->getCurrentPage()->getLayers()) {
            res += l->getName();
        }
        return res;
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

}  // namespace xoj::sidebar_test
