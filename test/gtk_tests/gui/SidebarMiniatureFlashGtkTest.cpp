/*
 * Xournal++
 *
 * What the sidebar miniatures show before their preview job has delivered. The scheduler is stopped, so that the first
 * picture of a miniature can be looked at.
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include <cairo.h>
#include <gtk/gtk.h>

#include "control/pages/PageController.h"
#include "control/settings/RecolorParameters.h"
#include "gui/sidebar/previews/page/SidebarPreviewPageEntry.h"
#include "gui/sidebar/previews/page/SidebarPreviewPages.h"
#include "model/Layer.h"
#include "model/PageType.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "util/Color.h"
#include "util/raii/CairoWrappers.h"

#include "DocumentEdit.h"
#include "SidebarGtkFixture.h"

namespace {
using namespace xoj::sidebar_test;

constexpr size_t LAYERSTACK_TAB = 3;

constexpr uint32_t DARK = 0x303030;
constexpr uint32_t WHITE = 0xffffff;
constexpr uint32_t RED = 0xff0000;
constexpr uint32_t GREEN = 0x00ff00;

/// The colour in the middle of what the widget draws now
uint32_t colourOf(GtkWidget* widget) {
    const int w = gtk_widget_get_width(widget);
    const int h = gtk_widget_get_height(widget);
    if (w <= 0 || h <= 0) {
        ADD_FAILURE() << "The widget has no size";
        return 0;
    }
    GtkSnapshot* snapshot = gtk_snapshot_new();
    GTK_WIDGET_GET_CLASS(widget)->snapshot(widget, snapshot);
    GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
    if (!node) {
        ADD_FAILURE() << "Nothing drawn";
        return 0;
    }
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
    {
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        gsk_render_node_draw(node, cr.get());
    }
    gsk_render_node_unref(node);
    cairo_surface_flush(surface.get());
    const auto* line =
            cairo_image_surface_get_data(surface.get()) + (h / 2) * cairo_image_surface_get_stride(surface.get());
    return reinterpret_cast<const uint32_t*>(line)[w / 2] & 0xffffffU;
}

GtkWidget* miniatureIn(GtkWidget* item) {
    GtkWidget* area = findWidget(item, [](GtkWidget* w) { return GTK_IS_DRAWING_AREA(w); });
    EXPECT_NE(area, nullptr);
    return area;
}

/// The widget, once GTK has given it a size: a busy machine takes longer to show a tab
GtkWidget* sized(const std::function<GtkWidget*()>& find) {
    EXPECT_TRUE(waitFor([&find]() {
        GtkWidget* w = find();
        return w && gtk_widget_get_width(w) > 0 && gtk_widget_get_height(w) > 0;
    }));
    return find();
}

class SidebarMiniatureFlashGtkTest: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        // No ruling under the pixel looked at
        edit([this](const DocumentWrite& write) { page()->setBackgroundType(write, PageType(PageTypeFormat::Plain)); });
        showTab(PAGES_TAB);
    }

    PageRef page() const { return control->getDocument()->getPage(0); }

    /// Miniatures are not rendered until deliver()
    void holdBack() { control->getScheduler()->stop(); }
    void deliver() { control->getScheduler()->start(); }

    void recolourMiniatures() {
        RecolorParameters params;
        params.recolorizeSidebarMiniatures = true;
        params.recolor = Recolor(ColorU8(0x00, 0x00, 0xff, 0xff), ColorU8(0x00, 0x00, 0x00, 0xff));
        control->getSettings()->setRecolorParameters(std::move(params));
    }

    /// A thick stroke over the whole page, on the current layer
    Stroke* fillLayer(uint32_t colour) {
        auto stroke = std::make_unique<Stroke>();
        Stroke* added = stroke.get();
        stroke->setColor(Color(0xff000000U | colour));
        stroke->setWidth(2 * page()->getHeight());
        stroke->addPoint(Point(0, page()->getHeight() / 2));
        stroke->addPoint(Point(page()->getWidth(), page()->getHeight() / 2));
        edit([&](const DocumentWrite& write) { page()->getSelectedLayer()->addElement(write, std::move(stroke)); });
        control->firePageChanged(0);
        return added;
    }

    GtkWidget* layerMiniature(int rowNumber) const {
        return sized([=, this]() { return miniatureIn(row(rowNumber)); });
    }
    GtkWidget* backgroundMiniature() const {
        return sized([this]() { return miniatureIn(shown("layerBackgroundRow")); });
    }
    GtkWidget* pageMiniature(int number) const {
        return sized([=, this]() { return miniatureIn(card(number)); });
    }

    bool waitForColour(const std::function<GtkWidget*()>& miniature, uint32_t colour) {
        return waitFor([&]() { return colourOf(miniature()) == colour; });
    }
};

TEST_F(SidebarMiniatureFlashGtkTest, theFirstPictureOfARowIsTheEmptyPage) {
    edit([this](const DocumentWrite& write) { page()->setBackgroundColor(write, Color(0xff000000U | DARK)); });
    holdBack();
    for (const size_t tab: {LAYERS_TAB, LAYERSTACK_TAB}) {
        showTab(tab);
        EXPECT_EQ(colourOf(layerMiniature(0)), DARK) << tab;
        EXPECT_EQ(colourOf(backgroundMiniature()), DARK) << tab;
    }
}

TEST_F(SidebarMiniatureFlashGtkTest, theFirstPictureOfANewPageCardIsTheEmptyPage) {
    edit([this](const DocumentWrite& write) { page()->setBackgroundColor(write, Color(0xff000000U | DARK)); });
    holdBack();
    control->getPageController().duplicatePages(control->getPageController().selectedPages());
    runMainLoop();
    ASSERT_EQ(control->getDocument()->getPageCount(), 2U);
    EXPECT_EQ(colourOf(pageMiniature(1)), DARK);
}

TEST_F(SidebarMiniatureFlashGtkTest, theEmptyPageFollowsTheBackground) {
    holdBack();
    showTab(LAYERS_TAB);
    EXPECT_EQ(colourOf(backgroundMiniature()), WHITE);

    // PDF pages are rendered on white
    edit([this](const DocumentWrite& write) {
        page()->setBackgroundColor(write, Color(0xff000000U | DARK));
        page()->setBackgroundType(write, PageType(PageTypeFormat::Pdf));
    });
    layers()->fireRebuildLayerMenu();
    showTab(PAGES_TAB);
    showTab(LAYERSTACK_TAB);
    EXPECT_EQ(colourOf(backgroundMiniature()), WHITE);
}

TEST_F(SidebarMiniatureFlashGtkTest, theEmptyPageIsRecolouredLikeTheRenderedOne) {
    recolourMiniatures();
    holdBack();
    showTab(LAYERS_TAB);
    const uint32_t first = colourOf(layerMiniature(0));
    EXPECT_NE(first, WHITE);
    deliver();
    runMainLoop(300);  // The picture must not change: give it the time to arrive
    EXPECT_EQ(colourOf(layerMiniature(0)), first);
}

TEST_F(SidebarMiniatureFlashGtkTest, aThumbnailOfAMiniatureNeverDrawnIsTheEmptyPage) {
    edit([this](const DocumentWrite& write) { page()->setBackgroundColor(write, Color(0xff000000U | DARK)); });
    holdBack();
    SidebarPreviewPages pages(control.get());
    SidebarPreviewPageEntry entry(&pages, page(), 0);
    for (const bool recoloured: {false, true}) {
        if (recoloured) {
            recolourMiniatures();
        }
        GtkWidget* window = gtk_window_new();
        GtkWidget* copy = entry.createThumbnailCopy(1.0);
        // Else the window stretches the copy beyond the picture
        gtk_widget_set_halign(copy, GTK_ALIGN_START);
        gtk_widget_set_valign(copy, GTK_ALIGN_START);
        gtk_window_set_child(GTK_WINDOW(window), copy);
        gtk_window_present(GTK_WINDOW(window));
        ASSERT_TRUE(waitFor([copy]() { return gtk_widget_get_width(copy) > 0; }));
        if (recoloured) {
            EXPECT_NE(colourOf(copy), DARK);
        } else {
            EXPECT_EQ(colourOf(copy), DARK);
        }
        gtk_window_destroy(GTK_WINDOW(window));
    }
}

TEST_F(SidebarMiniatureFlashGtkTest, aReopenedTabStartsWithThePreviousPictures) {
    edit([this](const DocumentWrite& write) { page()->setBackgroundColor(write, Color(0xff000000U | DARK)); });
    for (const size_t tab: {LAYERS_TAB, LAYERSTACK_TAB}) {
        showTab(tab);
        Stroke* stroke = fillLayer(RED);
        Layer* filled = page()->getSelectedLayer();
        ASSERT_TRUE(waitForColour([this]() { return layerMiniature(0); }, RED)) << tab;

        holdBack();
        showTab(PAGES_TAB);
        // Changed while the tab is closed
        edit([&]() { stroke->setColor(Color(0xff000000U | GREEN)); });
        showTab(tab);
        EXPECT_EQ(colourOf(layerMiniature(0)), RED) << tab;
        deliver();
        EXPECT_TRUE(waitForColour([this]() { return layerMiniature(0); }, GREEN)) << tab;

        edit([&](const DocumentWrite& write) { filled->removeElement(write, stroke); });
    }
}

TEST_F(SidebarMiniatureFlashGtkTest, aMovedOrAddedLayerKeepsThePictures) {
    edit([this](const DocumentWrite& write) { page()->setBackgroundColor(write, Color(0xff000000U | DARK)); });
    for (const size_t tab: {LAYERS_TAB, LAYERSTACK_TAB}) {
        showTab(tab);
        while (page()->getLayerCount() > 1) {
            layers()->deleteCurrentLayer();
        }
        layers()->addNewLayer(false);
        runMainLoop();
        Stroke* stroke = fillLayer(RED);
        Layer* filled = page()->getSelectedLayer();
        ASSERT_TRUE(waitForColour([this]() { return layerMiniature(0); }, RED)) << tab;
        ASSERT_TRUE(waitForColour([this]() { return layerMiniature(1); }, DARK)) << tab;

        holdBack();
        layers()->moveLayerTo(2, 1);
        runMainLoop();
        EXPECT_EQ(colourOf(layerMiniature(1)), RED) << tab;
        EXPECT_EQ(colourOf(layerMiniature(0)), DARK) << tab;

        layers()->addNewLayer(false);
        runMainLoop();
        ASSERT_EQ(page()->getLayerCount(), 3U);
        EXPECT_EQ(colourOf(layerMiniature(2)), RED) << tab;
        for (int newOrEmpty: {0, 1}) {
            EXPECT_EQ(colourOf(layerMiniature(newOrEmpty)), DARK) << tab;
        }
        deliver();
        runMainLoop(300);  // The picture must not change: give it the time to arrive
        EXPECT_EQ(colourOf(layerMiniature(2)), RED) << tab;
        edit([&](const DocumentWrite& write) { filled->removeElement(write, stroke); });
    }
}

TEST_F(SidebarMiniatureFlashGtkTest, aPreviousPictureIsRecolouredOnce) {
    recolourMiniatures();
    showTab(LAYERS_TAB);
    const uint32_t empty = colourOf(layerMiniature(0));
    fillLayer(RED);
    ASSERT_TRUE(waitFor([&] { return colourOf(layerMiniature(0)) != empty; }));
    const uint32_t delivered = colourOf(layerMiniature(0));

    holdBack();
    showTab(PAGES_TAB);
    showTab(LAYERS_TAB);
    EXPECT_EQ(colourOf(layerMiniature(0)), delivered);
}

}  // namespace
