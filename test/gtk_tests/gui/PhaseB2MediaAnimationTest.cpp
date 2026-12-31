#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <vector>

#include <adwaita.h>
#include <cairo.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "control/settings/RecolorParameters.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/tools/EraseHandler.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "control/xojfile/SaveHandler.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/MediaAnimationController.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/scroll/ScrollHandling.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/PageRef.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"
#include "util/Color.h"
#include "util/Matrix.h"
#include "util/PathUtil.h"
#include "util/raii/CairoWrappers.h"
#include "view/DocumentView.h"

#include "DocumentEdit.h"
#include "WaitFor.h"
#include "filesystem.h"

namespace {
using xoj::test::waitFor;

int drainMainContext(int maxIterations = 250) {
    int count = 0;
    while (count < maxIterations && g_main_context_iteration(nullptr, false)) {
        ++count;
    }
    return count;
}

void appendLE16(std::string& out, uint16_t v) {
    out.push_back(static_cast<char>(v & 0xFFU));
    out.push_back(static_cast<char>((v >> 8U) & 0xFFU));
}

/// Encodes an uncompressed GIF LZW stream (LZW min code size 2, 4-color table: 0=red, 1=blue, 2=green, 3=transparent).
std::string encodeGifPixels(const std::vector<uint8_t>& pixels) {
    std::string out;
    out.push_back(0x02);  // LZW minimum code size = 2
    std::string lzwBytes;
    uint32_t bitBuf = 0;
    int bitCount = 0;
    auto emitCode = [&](uint16_t code, int width) {
        bitBuf |= (static_cast<uint32_t>(code) << bitCount);
        bitCount += width;
        while (bitCount >= 8) {
            lzwBytes.push_back(static_cast<char>(bitBuf & 0xFFU));
            bitBuf >>= 8U;
            bitCount -= 8;
        }
    };

    // Emit Clear (4) every 2 pixels so nextCode never reaches 8 and codeWidth stays 3 bits.
    emitCode(4, 3);
    size_t countSinceClear = 0;
    for (uint8_t px: pixels) {
        if (countSinceClear >= 2) {
            emitCode(4, 3);
            countSinceClear = 0;
        }
        emitCode(px, 3);
        ++countSinceClear;
    }
    emitCode(5, 3);  // EOI
    if (bitCount > 0) {
        lzwBytes.push_back(static_cast<char>(bitBuf & 0xFFU));
    }

    size_t pos = 0;
    while (pos < lzwBytes.size()) {
        const size_t n = std::min<size_t>(255, lzwBytes.size() - pos);
        out.push_back(static_cast<char>(n));
        out.append(lzwBytes.data() + pos, n);
        pos += n;
    }
    out.push_back(0x00);
    return out;
}

/// 2-frame 8x4 animated GIF with transparent pixels and disposal=2 (restore to background):
/// - Frame 0: left 4x4 opaque RED (idx 0), right 4x4 TRANSPARENT (idx 3)
/// - Frame 1: left 4x4 TRANSPARENT (idx 3), right 4x4 opaque BLUE (idx 1)
std::string makeTransparentTwoFrameGif(uint16_t delayCs = 10) {
    using namespace std::string_view_literals;
    constexpr uint16_t W = 8;
    constexpr uint16_t H = 4;

    std::string gif;
    gif += "GIF89a"sv;
    appendLE16(gif, W);
    appendLE16(gif, H);
    gif.push_back(static_cast<char>(0x91));  // GCT present (4 colors), 2-bit
    gif.push_back(0x00);
    gif.push_back(0x00);

    // GCT: 0=red, 1=blue, 2=green, 3=black(transparent)
    gif += "\xFF\x00\x00"sv;
    gif += "\x00\x00\xFF"sv;
    gif += "\x00\xFF\x00"sv;
    gif += "\x00\x00\x00"sv;

    // NETSCAPE2.0 infinite loop
    gif += "\x21\xFF\x0BNETSCAPE2.0\x03\x01\x00\x00\x00"sv;

    for (int f = 0; f < 2; ++f) {
        gif += "\x21\xF9\x04"sv;
        gif.push_back(0x09);  // disposal=2 (restore to background), transparent flag=1
        appendLE16(gif, delayCs);
        gif.push_back(0x03);  // transparent color index = 3
        gif.push_back(0x00);

        gif.push_back(0x2C);
        appendLE16(gif, 0);
        appendLE16(gif, 0);
        appendLE16(gif, W);
        appendLE16(gif, H);
        gif.push_back(0x00);

        std::vector<uint8_t> pixels(W * H, 3);
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                if (f == 0 && x < W / 2) {
                    pixels[y * W + x] = 0;  // RED
                } else if (f == 1 && x >= W / 2) {
                    pixels[y * W + x] = 1;  // BLUE
                }
            }
        }
        gif += encodeGifPixels(pixels);
    }
    gif.push_back(0x3B);
    return gif;
}

/// A frame delay far longer than any test run: the animation only moves when the test advances its time
constexpr uint16_t HELD_DELAY_CS = 60'000;
constexpr gint64 HELD_FRAME_US = HELD_DELAY_CS * G_GINT64_CONSTANT(10'000);

struct RenderedImage {
    xoj::util::CairoSurfaceSPtr surf;
    int width = 0;
    int height = 0;

    ColorU8 rgb(int x, int y) const {
        const auto* row = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(surf.get()) +
                                                            y * cairo_image_surface_get_stride(surf.get()));
        const uint32_t px = row[x];
        return ColorU8{static_cast<uint8_t>((px >> 16) & 0xffU), static_cast<uint8_t>((px >> 8) & 0xffU),
                       static_cast<uint8_t>(px & 0xffU)};
    }
};

class PhaseB2MediaAnimationTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.PhaseB2MediaAnimationTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        GError* regErr = nullptr;
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, &regErr))
                << (regErr ? regErr->message : "unknown error");

        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        auto* settings = control->getSettings();
        settings->setAutosaveEnabled(false);
        settings->setDrawDirModsEnabled(false);
        settings->setSnapGrid(false);
        settings->setSnapRotation(false);
        {
            auto rec = settings->getRecolorParameters();
            rec.recolorizeMainView = false;
            rec.recolorizeSidebarMiniatures = false;
            settings->setRecolorParameters(std::move(rec));
        }

        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        ASSERT_TRUE(control->getCurrentPage());

        window->show(nullptr);
        ASSERT_TRUE(waitFor([&]() {
            GtkWidget* w = canvas();
            return w && gtk_widget_get_mapped(w) && gtk_widget_get_width(w) > 0 && gtk_widget_get_height(w) > 0;
        }));
        control->getZoomControl()->setZoom(1.0);
        control->getScheduler()->start();
        drainMainContext();
    }

    void TearDown() override {
        if (control) {
            control->clearSelection();
            control->getScheduler()->stop();
            drainMainContext();
        }
        if (window) {
            gtk_window_set_focus(GTK_WINDOW(window->getWindow()), nullptr);
            gtk_widget_set_visible(window->getWindow(), false);
            drainMainContext();
        }
        window.reset();
        drainMainContext();
        control.reset();
        if (app) {
            g_object_unref(app);
            app = nullptr;
        }
        drainMainContext();
    }

    GtkWidget* canvas() const { return window->getXournal()->getWidget(); }
    XournalView* xv() const { return window->getXournal(); }
    xoj::gui::MediaAnimationController* mc() const { return xv()->getMediaAnimationController(); }

    /// Runs `change` while the scheduler is held, so that the rerender it requests is still pending when it returns,
    /// then waits until that rerender is in the buffer of `pv`
    template <typename Change>
    ::testing::AssertionResult rerenderAfter(XojPageView* pv, Change&& change) {
        auto* scheduler = control->getScheduler();
        uint64_t genBefore = 0;
        {
            std::lock_guard held(*scheduler);
            genBefore = pv->getBufferGeneration();
            change();
        }
        if (!waitFor([&]() { return pv->getBufferGeneration() > genBefore; })) {
            return ::testing::AssertionFailure() << "the page buffer was not rerendered";
        }
        scheduler->finishTask();
        return ::testing::AssertionSuccess();
    }

    RenderedImage renderCanvas(int scale = 1) const {
        GtkWidget* w = canvas();
        const int width = gtk_widget_get_width(w);
        const int height = gtk_widget_get_height(w);
        GtkSnapshot* snapshot = gtk_snapshot_new();
        gtk_snapshot_scale(snapshot, static_cast<float>(scale), static_cast<float>(scale));
        GTK_WIDGET_GET_CLASS(w)->snapshot(w, snapshot);
        GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);

        GskRenderer* renderer = gsk_cairo_renderer_new();
        EXPECT_TRUE(gsk_renderer_realize_for_display(renderer, gtk_widget_get_display(w), nullptr));
        graphene_rect_t viewport =
                GRAPHENE_RECT_INIT(0.f, 0.f, static_cast<float>(width * scale), static_cast<float>(height * scale));
        GdkTexture* texture = gsk_renderer_render_texture(renderer, node, &viewport);
        cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width * scale, height * scale);
        gdk_texture_download(texture, cairo_image_surface_get_data(s),
                             static_cast<gsize>(cairo_image_surface_get_stride(s)));
        cairo_surface_mark_dirty(s);
        g_object_unref(texture);
        gsk_render_node_unref(node);
        gsk_renderer_unrealize(renderer);
        g_object_unref(renderer);
        return {xoj::util::CairoSurfaceSPtr(s, xoj::util::adopt), width * scale, height * scale};
    }

    xoj::util::Point<int> pageOriginInWidget(size_t pageIdx) const {
        auto* pv = xv()->getViewFor(pageIdx);
        auto pos = pv->getPixelPosition();
        auto* scroll = xv()->getScrollHandling();
        const int sx = static_cast<int>(std::round(gtk_adjustment_get_value(scroll->getHorizontal())));
        const int sy = static_cast<int>(std::round(gtk_adjustment_get_value(scroll->getVertical())));
        return {pos.x - sx, pos.y - sy};
    }

    const Image* addAnimatedGifToPage(size_t pageIdx, const std::string& gifBytes, xoj::util::Matrix tf,
                                      bool pushUndo = true) {
        PageRef page = control->getDocument()->getPage(pageIdx);
        Layer* layer = page->getSelectedLayer();
        auto img = std::make_unique<Image>();
        img->setImage(gifBytes);
        img->setTransformation(tf);
        const Image* ptr = img.get();

        if (pushUndo) {
            xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page, *layer,
                                    std::move(img));
        } else {
            layer->addElement(DocumentWrite(*control->getDocument()), std::move(img));
        }
        page->fireElementChanged(ptr);
        return ptr;
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

TEST_F(PhaseB2MediaAnimationTest, UafAndAbaStressAcrossUndoRedoSelectionMoveAndPageDelete) {
    control->getPageBackgroundChangeController()->insertNewPage(1);
    xv()->scrollTo(0);
    drainMainContext();
    ASSERT_TRUE(waitFor([&]() { return xv()->getViewFor(0)->hasBuffer(); }));

    const std::string gifBytes = makeTransparentTwoFrameGif(10);
    const Image* imgPtr = addAnimatedGifToPage(0, gifBytes, xoj::util::Matrix::SCALING(10.0, 10.0).translate(4, 4));
    ASSERT_EQ(mc()->getActiveSessionCount(), 1U);
    ASSERT_TRUE(mc()->isTimerActive());

    const gint64 t0 = g_get_monotonic_time();
    ASSERT_TRUE(mc()->advanceForTesting(t0 + 150'000));

    // Undo insertion (moves ownership out of Layer into UndoAction)
    control->getUndoRedoHandler()->undo();
    drainMainContext();
    EXPECT_EQ(mc()->getActiveSessionCount(), 0U);
    EXPECT_FALSE(mc()->isTimerActive());
    // Advancing after undo must never dereference freed/removed pointers
    ASSERT_TRUE(mc()->advanceForTesting(t0 + 300'000));

    // Force ABA pressure by inserting & freeing an unrelated Image while undone
    {
        auto decoy = std::make_unique<Image>();
        decoy->setImage(gifBytes);
        decoy->setTransformation(xoj::util::Matrix::SCALING(8.0, 8.0));
    }

    // Redo restores the element to the Layer
    control->getUndoRedoHandler()->redo();
    drainMainContext();
    EXPECT_EQ(mc()->getActiveSessionCount(), 1U);
    EXPECT_TRUE(mc()->isTimerActive());
    ASSERT_TRUE(mc()->advanceForTesting(t0 + 450'000));

    // Move into EditSelection, advance, translate across pages, clearSelection
    PageRef page0 = control->getDocument()->getPage(0);
    auto sel = SelectionFactory::createFromElementOnActiveLayer(control.get(), page0, xv()->getViewFor(0), imgPtr);
    xv()->setSelection(sel.release());
    drainMainContext();
    EXPECT_EQ(mc()->getActiveSessionCount(), 1U);
    ASSERT_TRUE(mc()->advanceForTesting(t0 + 600'000));
    (void)renderCanvas();

    xv()->getSelection()->moveSelection(20.0, 20.0, true);
    ASSERT_TRUE(mc()->advanceForTesting(t0 + 750'000));
    xv()->clearSelection();
    drainMainContext();
    EXPECT_EQ(mc()->getActiveSessionCount(), 1U);
    EXPECT_EQ(mc()->getUnobstructedOverlayCount(), 1U);

    // Delete page 0 while session is active -> must drop cleanly before/during viewPages erasure
    control->getScrollHandler()->scrollToPage(0);
    drainMainContext();
    control->getPageController().deletePages(control->getPageController().selectedPages());
    drainMainContext();
    EXPECT_EQ(mc()->getActiveSessionCount(), 0U);
    EXPECT_FALSE(mc()->isTimerActive());
    ASSERT_TRUE(mc()->advanceForTesting(t0 + 900'000));
}

TEST_F(PhaseB2MediaAnimationTest, LazyLoadedAnimatedGifFromXoppDiscoveredWithoutRenderJob) {
    const fs::path xoppPath = Util::getTmpDirSubfolder() / "phaseb2-lazy-gif.xopp";
    {
        DocumentHandler dummyHandler;
        Document doc(&dummyHandler);
        auto page = std::make_shared<XojPage>(595.0, 842.0);
        auto img = std::make_unique<Image>();
        img->setImage(makeTransparentTwoFrameGif(10));
        img->setTransformation(xoj::util::Matrix::SCALING(10.0, 10.0).translate(2.0, 2.0));
        img->setNaturalSize({8.0, 4.0});
        page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(img));
        doc.addPage(xoj::test::writeTo(doc), page);

        SaveHandler saver;
        saver.prepareSave(&doc, xoppPath);
        saver.saveTo(xoppPath);
        ASSERT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();
    }

    // The window must be mapped and laid out before the load, otherwise (e.g. under a headless compositor) the
    // controller has no visible page to scan yet. This is independent of the discovery-without-RenderJob check.
    ASSERT_TRUE(waitFor([&]() { return xv()->getViewFor(0)->hasBuffer(); }));

    // Stop scheduler first to verify discovery happens purely on document load/sync without needing RenderJob!
    control->getScheduler()->stop();
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(xoppPath, false, -1, [](bool) {});
    // The GIF sits at the top of the page; make sure the viewport shows it (the initial scroll offset is not
    // guaranteed), then wait for the controller to discover it. The scheduler is stopped, so no RenderJob can help.
    xv()->scrollTo(0);
    ASSERT_TRUE(waitFor([&]() { return mc()->getActiveSessionCount() == 1U; }));

    PageRef loadedPage = control->getDocument()->getPage(0);
    ASSERT_TRUE(loadedPage);
    const Element* loadedElem = loadedPage->getSelectedLayer()->getElementsView().front();
    ASSERT_EQ(loadedElem->getType(), ELEMENT_IMAGE);
    const auto* loadedImg = static_cast<const Image*>(loadedElem);
    EXPECT_FALSE(loadedImg->isDecoded()) << "Image in freshly opened .xopp must remain lazy-loaded";
    EXPECT_TRUE(loadedImg->isAnimated());

    EXPECT_EQ(mc()->getActiveSessionCount(), 1U)
            << "MediaAnimationController must discover lazy-loaded animated GIF immediately on load";
    EXPECT_EQ(mc()->getUnobstructedOverlayCount(), 1U);
    EXPECT_TRUE(mc()->isTimerActive());

    control->getScheduler()->start();
    ASSERT_TRUE(waitFor([&]() { return xv()->getViewFor(0)->hasBuffer(); }));
    fs::remove(xoppPath);
}

TEST_F(PhaseB2MediaAnimationTest, VisibilityLayerPresentationAndPowerGating) {
    control->getPageBackgroundChangeController()->insertNewPage(1);
    xv()->scrollTo(0);
    drainMainContext();
    ASSERT_TRUE(waitFor([&]() { return xv()->getViewFor(0)->hasBuffer(); }));

    const std::string gifBytes = makeTransparentTwoFrameGif(10);
    // Place GIF near top-left of page 0 (0..80, 0..40)
    addAnimatedGifToPage(0, gifBytes, xoj::util::Matrix::SCALING(10.0, 10.0));
    ASSERT_EQ(mc()->getActiveSessionCount(), 1U);
    EXPECT_TRUE(mc()->isTimerActive());
    EXPECT_TRUE(mc()->hasToplevelWatcher());

    // 1. Scroll offscreen -> 0 active sessions, timer stopped
    xv()->getLayout()->scrollRelative(0.0, 900.0);
    drainMainContext();
    EXPECT_EQ(mc()->getActiveSessionCount(), 0U);
    EXPECT_FALSE(mc()->isTimerActive());

    // Scroll back onscreen -> resumes
    xv()->scrollTo(0);
    drainMainContext();
    EXPECT_EQ(mc()->getActiveSessionCount(), 1U);
    EXPECT_TRUE(mc()->isTimerActive());

    // 2. Hidden layer -> 0 active sessions, timer stopped
    control->getLayerController()->setLayerVisible(1, false);
    drainMainContext();
    EXPECT_EQ(mc()->getActiveSessionCount(), 0U);
    EXPECT_FALSE(mc()->isTimerActive());

    control->getLayerController()->setLayerVisible(1, true);
    drainMainContext();
    EXPECT_EQ(mc()->getActiveSessionCount(), 1U);
    EXPECT_TRUE(mc()->isTimerActive());

    // 3. Toplevel minimized & suspended gating -> timer paused immediately
    mc()->setForcedToplevelStateForTesting(GDK_TOPLEVEL_STATE_MINIMIZED);
    EXPECT_TRUE(mc()->isToplevelPaused());
    EXPECT_EQ(mc()->getActiveSessionCount(), 0U);
    EXPECT_FALSE(mc()->isTimerActive());

#if GTK_CHECK_VERSION(4, 12, 0)
    mc()->setForcedToplevelStateForTesting(GDK_TOPLEVEL_STATE_SUSPENDED);
    EXPECT_TRUE(mc()->isToplevelPaused());
    EXPECT_EQ(mc()->getActiveSessionCount(), 0U);
    EXPECT_FALSE(mc()->isTimerActive());
#endif

    mc()->setForcedToplevelStateForTesting(GDK_TOPLEVEL_STATE_FOCUSED);
    EXPECT_FALSE(mc()->isToplevelPaused());
    EXPECT_EQ(mc()->getActiveSessionCount(), 1U);
    EXPECT_TRUE(mc()->isTimerActive());
    mc()->setForcedToplevelStateForTesting(std::nullopt);

    // 4. Unmapped widget -> timer paused, watcher detached; re-mapped -> resumes
    gtk_widget_set_visible(window->getWindow(), false);
    drainMainContext();
    EXPECT_FALSE(gtk_widget_get_mapped(canvas()));
    EXPECT_EQ(mc()->getActiveSessionCount(), 0U);
    EXPECT_FALSE(mc()->isTimerActive());
    EXPECT_FALSE(mc()->hasToplevelWatcher());

    window->show(nullptr);
    ASSERT_TRUE(waitFor([&]() { return gtk_widget_get_mapped(canvas()); }));
    drainMainContext();
    EXPECT_EQ(mc()->getActiveSessionCount(), 1U);
    EXPECT_TRUE(mc()->isTimerActive());
    EXPECT_TRUE(mc()->hasToplevelWatcher());

    // 5. Presentation Mode: GIF on non-current page must NOT tick
    // Place GIF near center of page 1 so it is visible when page 1 is centered in Presentation Mode
    addAnimatedGifToPage(1, gifBytes, xoj::util::Matrix::SCALING(10.0, 10.0).translate(20.0, 30.0));
    control->setViewPresentationMode(true);
    drainMainContext();
    xv()->scrollTo(1);
    drainMainContext();
    // Only page 1's GIF should be active, even if page 0 was previously in view
    EXPECT_EQ(mc()->getActiveSessionCount(), 1U);

    // Remove GIF from page 1 and view page 1 in Presentation Mode: page 0's GIF must not tick!
    PageRef page1 = control->getDocument()->getPage(1);
    page1->getSelectedLayer()->clearNoFree(DocumentWrite(*control->getDocument()));
    page1->firePageChanged();
    drainMainContext();
    EXPECT_EQ(mc()->getActiveSessionCount(), 0U)
            << "Presentation Mode must never tick animated GIF on non-active page 0";
    EXPECT_FALSE(mc()->isTimerActive());

    control->setViewPresentationMode(false);
}

TEST_F(PhaseB2MediaAnimationTest, ZeroRenderJobGpuOverlayTransparencyAndOcclusionFallback) {
    ASSERT_TRUE(waitFor([&]() { return xv()->getViewFor(0)->hasBuffer(); }));
    auto* pv = xv()->getViewFor(0);
    auto* scheduler = control->getScheduler();

    // 8x4 GIF scaled 10x -> 80x40 at page coords (40, 40)
    // Left half [40..80, 40..80]: Frame 0 = RED, Frame 1 = TRANSPARENT
    // Right half [80..120, 40..80]: Frame 0 = TRANSPARENT, Frame 1 = BLUE
    const std::string gifBytes = makeTransparentTwoFrameGif(8);  // 80ms per frame
    // Verify frame 0 pixels: left half RED, right half WHITE (background).
    // Looked at before the main loop runs again, hence before the animation timer can leave frame 0.
    const Image* imgPtr = nullptr;
    auto checkFrame0 = [&]() {
        const RenderedImage frame0Img = renderCanvas(1);
        const auto stats = gtk_xournal_get_last_snapshot_stats(canvas());
        EXPECT_EQ(stats.animatedMediaOverlayNodes, 1U);
        const auto orig = pageOriginInWidget(0);
        const ColorU8 bgPx = frame0Img.rgb(orig.x + 15, orig.y + 15);
        const ColorU8 leftPx = frame0Img.rgb(orig.x + 55, orig.y + 55);
        const ColorU8 rightPx = frame0Img.rgb(orig.x + 95, orig.y + 55);
        EXPECT_GT(leftPx.red, 220U) << "bg=" << int(bgPx.red) << "," << int(bgPx.green) << "," << int(bgPx.blue)
                                    << " left=" << int(leftPx.red) << "," << int(leftPx.green) << ","
                                    << int(leftPx.blue) << " right=" << int(rightPx.red) << "," << int(rightPx.green)
                                    << "," << int(rightPx.blue) << " orig=" << orig.x << "," << orig.y;
        EXPECT_LT(leftPx.blue, 30U) << "left=" << int(leftPx.red) << "," << int(leftPx.green) << ","
                                    << int(leftPx.blue);
        EXPECT_GT(rightPx.red, 230U) << "right=" << int(rightPx.red) << "," << int(rightPx.green) << ","
                                     << int(rightPx.blue);
        EXPECT_GT(rightPx.green, 230U);
        EXPECT_GT(rightPx.blue, 230U);
    };
    // The initial tile cleanup RenderJob has settled when this returns
    ASSERT_TRUE(rerenderAfter(pv, [&]() {
        imgPtr = addAnimatedGifToPage(0, gifBytes, xoj::util::Matrix::SCALING(10.0, 10.0).translate(4.0, 4.0));
        checkFrame0();
    }));

    // Record baseline RenderJobs count, then let the REAL GSource timer advance frames on the main loop!
    const uint64_t jobsBeforePlayback = scheduler->getRenderJobsEnqueuedCount();
    const gint64 tStart = g_get_monotonic_time();
    ASSERT_TRUE(waitFor([&]() {
        const RenderedImage img = renderCanvas(1);
        const auto orig = pageOriginInWidget(0);
        const ColorU8 rightPx = img.rgb(orig.x + 95, orig.y + 55);
        return rightPx.blue > 220U && rightPx.red < 30U;
    })) << "Real monotonic timer must advance GIF to frame 1 (blue right half)";

    // CRITICAL INVARIANT: ZERO RenderJobs enqueued during unobstructed GPU overlay playback!
    EXPECT_EQ(scheduler->getRenderJobsEnqueuedCount(), jobsBeforePlayback);

    // CRITICAL TRANSPARENCY INVARIANT: Left half of frame 1 is transparent -> MUST be WHITE (no frame 0 red ghosting)!
    {
        const RenderedImage frame1Img = renderCanvas(1);
        const auto stats = gtk_xournal_get_last_snapshot_stats(canvas());
        EXPECT_EQ(stats.animatedMediaOverlayNodes, 1U);
        EXPECT_EQ(stats.rasterPixels, 0);
        EXPECT_EQ(stats.texturesUpdated, 0U);
        const auto orig = pageOriginInWidget(0);
        const ColorU8 leftPx = frame1Img.rgb(orig.x + 55, orig.y + 55);
        EXPECT_GT(leftPx.red, 230U) << "Transparent frame 1 left half must not ghost frame 0 red";
        EXPECT_GT(leftPx.green, 230U);
        EXPECT_GT(leftPx.blue, 230U);
    }

    // Now add a higher-z GREEN stroke overlapping the GIF at (75..105, 50..70) -> must switch to occluded fallback!
    PageRef page0 = control->getDocument()->getPage(0);
    auto stroke = std::make_unique<Stroke>();
    stroke->setColor(Color(0x00FF00U));
    stroke->setWidth(12.0);
    stroke->addPoint(Point(75.0, 60.0));
    stroke->addPoint(Point(105.0, 60.0));
    const Stroke* strokePtr = stroke.get();
    // Wait for RenderJob to composite GIF + overlapping green stroke
    ASSERT_TRUE(rerenderAfter(pv, [&]() {
        page0->getSelectedLayer()->addElement(DocumentWrite(*control->getDocument()), std::move(stroke));
        page0->fireElementChanged(strokePtr);
        drainMainContext();

        EXPECT_EQ(mc()->getOccludedSessionCount(), 1U);
        EXPECT_EQ(mc()->getUnobstructedOverlayCount(), 0U);
    }));
    {
        const RenderedImage occImg = renderCanvas(1);
        const auto stats = gtk_xournal_get_last_snapshot_stats(canvas());
        EXPECT_EQ(stats.animatedMediaOverlayNodes, 0U);
        const auto orig = pageOriginInWidget(0);
        const ColorU8 overlapPx = occImg.rgb(orig.x + 95, orig.y + 60);
        EXPECT_GT(overlapPx.green, 200U) << "Higher-z stroke must composite cleanly on top of occluded GIF";
    }

    // Remove the overlapping stroke -> must transition cleanly back to unobstructed GPU overlay (0 RenderJobs on
    // ticks!)
    ASSERT_TRUE(rerenderAfter(pv, [&]() {
        page0->getSelectedLayer()->removeElement(DocumentWrite(*control->getDocument()), strokePtr);
        page0->firePageChanged();
        drainMainContext();

        EXPECT_EQ(mc()->getUnobstructedOverlayCount(), 1U);
        EXPECT_EQ(mc()->getOccludedSessionCount(), 0U);
    }));
    drainMainContext();

    // Ahead of the clock, so that both ticks are due however long the steps above took
    const gint64 tTick = std::max(tStart, g_get_monotonic_time());
    const uint64_t jobsAfterRestore = scheduler->getRenderJobsEnqueuedCount();
    ASSERT_TRUE(mc()->advanceForTesting(tTick + 400'000));
    ASSERT_TRUE(mc()->advanceForTesting(tTick + 500'000));
    EXPECT_EQ(scheduler->getRenderJobsEnqueuedCount(), jobsAfterRestore);
    (void)imgPtr;
}

TEST_F(PhaseB2MediaAnimationTest, TransformedOverlayAndRecolorizeMainView) {
    ASSERT_TRUE(waitFor([&]() { return xv()->getViewFor(0)->hasBuffer(); }));

    const std::string gifBytes = makeTransparentTwoFrameGif(HELD_DELAY_CS);
    // 1. Non-uniform scale + rotation + translation (maps 8x4 -> rotated rect near (120, 120))
    const xoj::util::Matrix tfRot = xoj::util::Matrix::TRANSLATION(120.0, 120.0).rotate(0.4).scale(12.0, 8.0);
    addAnimatedGifToPage(0, gifBytes, tfRot);

    // 2. Negative X scale (horizontal flip) at [120..200, 240..280]:
    //    Frame 0 RED left half [0..4] maps to RIGHT [160..200], Frame 1 BLUE right half [4..8] maps to LEFT [120..160].
    const xoj::util::Matrix tfFlip = xoj::util::Matrix::TRANSLATION(200.0, 240.0).scale(-10.0, 10.0);
    addAnimatedGifToPage(0, gifBytes, tfFlip);

    drainMainContext();

    const auto orig = pageOriginInWidget(0);
    const auto rotLeftCenter = tfRot * xoj::util::Point<double>{2.0, 2.0};
    const auto rotRightCenter = tfRot * xoj::util::Point<double>{6.0, 2.0};

    // Verify frame 0 pixels on BOTH rotated+scaled AND flipped overlays
    {
        const RenderedImage normalImg = renderCanvas(1);
        const auto normalStats = gtk_xournal_get_last_snapshot_stats(canvas());
        EXPECT_EQ(normalStats.animatedMediaOverlayNodes, 2U);

        const ColorU8 rotLeft0 = normalImg.rgb(orig.x + static_cast<int>(std::round(rotLeftCenter.x)),
                                               orig.y + static_cast<int>(std::round(rotLeftCenter.y)));
        const ColorU8 rotRight0 = normalImg.rgb(orig.x + static_cast<int>(std::round(rotRightCenter.x)),
                                                orig.y + static_cast<int>(std::round(rotRightCenter.y)));
        EXPECT_GT(rotLeft0.red, 220U);
        EXPECT_LT(rotLeft0.blue, 30U);
        EXPECT_GT(rotRight0.red, 230U);
        EXPECT_GT(rotRight0.green, 230U);
        EXPECT_GT(rotRight0.blue, 230U);

        // Flipped frame 0: RED is on the right half (x=180), transparent WHITE on the left half (x=140)
        const ColorU8 flipLeft0 = normalImg.rgb(orig.x + 140, orig.y + 260);
        const ColorU8 flipRight0 = normalImg.rgb(orig.x + 180, orig.y + 260);
        EXPECT_GT(flipLeft0.red, 230U);
        EXPECT_GT(flipLeft0.green, 230U);
        EXPECT_GT(flipLeft0.blue, 230U);
        EXPECT_GT(flipRight0.red, 220U);
        EXPECT_LT(flipRight0.blue, 30U);
    }

    // Advance to frame 1: rotated right half turns BLUE, flipped left half turns BLUE
    const gint64 t0 = g_get_monotonic_time();
    ASSERT_TRUE(mc()->advanceForTesting(t0 + HELD_FRAME_US * 3 / 2));
    drainMainContext();

    const RenderedImage frame1Normal = renderCanvas(1);
    const ColorU8 rotRight1 = frame1Normal.rgb(orig.x + static_cast<int>(std::round(rotRightCenter.x)),
                                               orig.y + static_cast<int>(std::round(rotRightCenter.y)));
    const ColorU8 flipLeft1 = frame1Normal.rgb(orig.x + 140, orig.y + 260);
    EXPECT_GT(rotRight1.blue, 220U);
    EXPECT_LT(rotRight1.red, 30U);
    EXPECT_GT(flipLeft1.blue, 220U);
    EXPECT_LT(flipLeft1.red, 30U);

    // Enable recolorizeMainView and verify the GPU color matrix actually recolors the animated GIF overlay pixels!
    auto* settings = control->getSettings();
    auto savedRecolor = settings->getRecolorParameters();
    auto recolor = savedRecolor;
    recolor.recolorizeMainView = true;
    const Recolor recolorMap(ColorU8{0x1e, 0x1e, 0x2e}, ColorU8{0xe6, 0xe6, 0xee});
    recolor.recolor = recolorMap;
    settings->setRecolorParameters(std::move(recolor));
    xv()->onSettingsChanged();
    drainMainContext();

    const RenderedImage recoloredImg = renderCanvas(1);
    const auto recolorStats = gtk_xournal_get_last_snapshot_stats(canvas());
    EXPECT_TRUE(recolorStats.recolorGpuActive);
    EXPECT_EQ(recolorStats.animatedMediaOverlayNodes, 2U);

    const ColorU8 actualRecoloredFlipLeft = recoloredImg.rgb(orig.x + 140, orig.y + 260);
    const ColorU8 expectedRecoloredFlipLeft = recolorMap.convertColor(flipLeft1);
    EXPECT_LE(std::abs(static_cast<int>(actualRecoloredFlipLeft.red) - static_cast<int>(expectedRecoloredFlipLeft.red)),
              4);
    EXPECT_LE(std::abs(static_cast<int>(actualRecoloredFlipLeft.green) -
                       static_cast<int>(expectedRecoloredFlipLeft.green)),
              4);
    EXPECT_LE(
            std::abs(static_cast<int>(actualRecoloredFlipLeft.blue) - static_cast<int>(expectedRecoloredFlipLeft.blue)),
            4);
    EXPECT_NE(flipLeft1.blue, actualRecoloredFlipLeft.blue);

    settings->setRecolorParameters(std::move(savedRecolor));
    xv()->onSettingsChanged();
    drainMainContext();
}

TEST_F(PhaseB2MediaAnimationTest, EditSelectionAnimatesAndResumesGpuOverlayOnDeselect) {
    control->getPageBackgroundChangeController()->insertNewPage(1);
    xv()->scrollTo(0);
    drainMainContext();
    ASSERT_TRUE(waitFor([&]() { return xv()->getViewFor(0)->hasBuffer(); }));
    auto* scheduler = control->getScheduler();

    const std::string gifBytes = makeTransparentTwoFrameGif(HELD_DELAY_CS);
    const Image* imgPtr = addAnimatedGifToPage(0, gifBytes, xoj::util::Matrix::SCALING(10.0, 10.0).translate(4.0, 4.0));
    ASSERT_EQ(mc()->getActiveSessionCount(), 1U);
    ASSERT_EQ(mc()->getUnobstructedOverlayCount(), 1U);

    // Select the animated GIF into EditSelection
    PageRef page0 = control->getDocument()->getPage(0);
    auto sel = SelectionFactory::createFromElementOnActiveLayer(control.get(), page0, xv()->getViewFor(0), imgPtr);
    xv()->setSelection(sel.release());
    drainMainContext();

    ASSERT_EQ(mc()->getActiveSessionCount(), 1U);
    ASSERT_EQ(mc()->getUnobstructedOverlayCount(), 0U);

    // Frame 0 in EditSelection: left half red
    {
        const RenderedImage img0 = renderCanvas(1);
        const auto stats = gtk_xournal_get_last_snapshot_stats(canvas());
        EXPECT_EQ(stats.animatedMediaOverlayNodes, 0U);
        const auto orig = pageOriginInWidget(0);
        const ColorU8 leftPx = img0.rgb(orig.x + 55, orig.y + 55);
        EXPECT_GT(leftPx.red, 200U);
    }

    // The second page is preloaded a while after scrolling, if it has no buffer yet: that job is not to be counted
    ASSERT_TRUE(waitFor([&]() { return xv()->getViewFor(0)->hasBuffer() && xv()->getViewFor(1)->hasBuffer(); }));

    // Advance to frame 1 while selected -> right half becomes blue, with 0 RenderJobs enqueued
    const uint64_t jobsDuringSelection = scheduler->getRenderJobsEnqueuedCount();
    const gint64 t0 = g_get_monotonic_time();
    ASSERT_TRUE(mc()->advanceForTesting(t0 + HELD_FRAME_US * 3 / 2));
    drainMainContext();
    {
        const RenderedImage img1 = renderCanvas(1);
        const auto orig = pageOriginInWidget(0);
        const ColorU8 rightPx = img1.rgb(orig.x + 95, orig.y + 55);
        EXPECT_GT(rightPx.blue, 200U);
    }
    EXPECT_EQ(scheduler->getRenderJobsEnqueuedCount(), jobsDuringSelection);

    // copySelection() places original on layer and keeps cloned Image tracked in EditSelection
    xv()->getSelection()->copySelection();
    drainMainContext();
    EXPECT_GE(mc()->getActiveSessionCount(), 1U);
    ASSERT_TRUE(mc()->advanceForTesting(t0 + HELD_FRAME_US * 3));
    drainMainContext();

    // Deselect -> resumes unobstructed GPU overlay cleanly (original + copied Image on page 0)
    xv()->clearSelection();
    drainMainContext();
    EXPECT_GE(mc()->getUnobstructedOverlayCount(), 1U);

    // Re-select an element on page 0, drag the selection onto page 1 so sourceView != view, and trigger pageDeleted(0)
    // directly while the drag goes on
    ASSERT_FALSE(page0->getSelectedLayer()->getElements().empty());
    const Element* movedTarget = page0->getSelectedLayer()->getElements().front().get();
    auto selCrossPage =
            SelectionFactory::createFromElementOnActiveLayer(control.get(), page0, xv()->getViewFor(0), movedTarget);
    xv()->setSelection(selCrossPage.release());
    drainMainContext();
    {
        auto* const sel = xv()->getSelection();
        const auto box = sel->getRect();
        const double zoom = window->getXournal()->getZoom();
        const double x = (box.x + box.width / 2) * zoom, y = (box.y + box.height / 2) * zoom;
        const double down = xv()->getViewFor(1)->getPixelPosition().y - xv()->getViewFor(0)->getPixelPosition().y;
        sel->mouseDown(CURSOR_SELECTION_MOVE, x, y);
        sel->mouseMove(x, y + down, false, false);
    }
    ASSERT_NE(xv()->getSelection(), nullptr);
    ASSERT_EQ(xv()->getSelection()->getSourceView(), xv()->getViewFor(0));
    ASSERT_EQ(xv()->getSelection()->getView(), xv()->getViewFor(1));

    control->getDocument()->deletePage(DocumentWrite(*control->getDocument()), 0);
    control->firePageDeleted(0);
    drainMainContext();
    EXPECT_EQ(xv()->getSelection(), nullptr);
    (void)renderCanvas(1);
}

TEST_F(PhaseB2MediaAnimationTest, HigherLayerOcclusionMinimizeDuringPendingRerenderAndStaticExport) {
    ASSERT_TRUE(waitFor([&]() { return xv()->getViewFor(0)->hasBuffer(); }));
    auto* pv = xv()->getViewFor(0);
    PageRef page0 = control->getDocument()->getPage(0);

    const std::string gifBytes = makeTransparentTwoFrameGif(HELD_DELAY_CS);
    addAnimatedGifToPage(0, gifBytes, xoj::util::Matrix::SCALING(10.0, 10.0).translate(4.0, 4.0));
    ASSERT_EQ(mc()->getUnobstructedOverlayCount(), 1U);

    // 1. Higher-layer occlusion vs hidden higher-layer:
    //    Add an overlapping stroke on a new top layer (Layer 2) -> GIF becomes occluded; hide Layer 2 -> unobstructed!
    control->getLayerController()->addNewLayer(false);
    ASSERT_EQ(page0->getLayerCount(), 2U);
    auto topStroke = std::make_unique<Stroke>();
    topStroke->setColor(Color(0x00FF00U));
    topStroke->setWidth(10.0);
    topStroke->addPoint(Point(50.0, 60.0));
    topStroke->addPoint(Point(110.0, 60.0));
    const Stroke* topStrokePtr = topStroke.get();
    page0->getSelectedLayer()->addElement(DocumentWrite(*control->getDocument()), std::move(topStroke));
    page0->fireElementChanged(topStrokePtr);
    drainMainContext();
    EXPECT_EQ(mc()->getOccludedSessionCount(), 1U);
    EXPECT_EQ(mc()->getUnobstructedOverlayCount(), 0U);

    control->getLayerController()->setLayerVisible(2, false);
    drainMainContext();
    EXPECT_EQ(mc()->getUnobstructedOverlayCount(), 1U);
    EXPECT_EQ(mc()->getOccludedSessionCount(), 0U);

    // 2. An erase, then a pageChanged() fired while Document::lock() is held: occluded -> unobstructed
    //    via deferred idle sync without EDEADLK.
    control->getLayerController()->setLayerVisible(2, true);
    drainMainContext();
    ASSERT_EQ(mc()->getOccludedSessionCount(), 1U);
    {
        control->getToolController().selectTool(TOOL_ERASER);
        control->getToolHandler()->setEraserType(ERASER_TYPE_DELETE_STROKE);
        EraseHandler eraser(control->getUndoRedoHandler(), control->getDocument(), page0, control->getToolHandler(),
                            pv);
        eraser.erase(80.0, 60.0);
        eraser.finalize();
        control->getDocument()->lock();
        page0->firePageChanged();
        control->getDocument()->unlock();
    }
    drainMainContext();
    // Wait for any remaining stroke fragment / rerender: remove Layer 2 stroke if partial, then check no deadlock
    page0->getSelectedLayer()->clearNoFree(DocumentWrite(*control->getDocument()));
    page0->firePageChanged();
    drainMainContext();
    EXPECT_EQ(mc()->getUnobstructedOverlayCount(), 1U);

    // 3. Minimize during pending rerender so RenderJob bakes Frame 0 into static buffer while session is dropped:
    //    On restore, MediaAnimationController MUST detect the buffer is NOT verified-clean and rerender it (no ghost!).
    auto occStroke = std::make_unique<Stroke>();
    occStroke->setColor(Color(0x00FF00U));
    occStroke->setWidth(10.0);
    occStroke->addPoint(Point(50.0, 60.0));
    occStroke->addPoint(Point(110.0, 60.0));
    const Stroke* occPtr = occStroke.get();
    ASSERT_TRUE(rerenderAfter(pv, [&]() {
        page0->getSelectedLayer()->addElement(DocumentWrite(*control->getDocument()), std::move(occStroke));
        page0->fireElementChanged(occPtr);
        drainMainContext();
    }));
    ASSERT_EQ(mc()->getOccludedSessionCount(), 1U);

    // Remove occluder and minimize BEFORE the RenderJob runs: it is held until both are done, so it renders while
    // minimized (skipInStaticTile=false!) and bakes Frame 0
    ASSERT_TRUE(rerenderAfter(pv, [&]() {
        page0->getSelectedLayer()->removeElement(DocumentWrite(*control->getDocument()), occPtr);
        page0->firePageChanged();
        mc()->setForcedToplevelStateForTesting(GDK_TOPLEVEL_STATE_MINIMIZED);
    }));

    // Restore from minimize -> must trigger cleanup RenderJob, then Frame 1 left half MUST be clean WHITE!
    ASSERT_TRUE(rerenderAfter(pv, [&]() {
        mc()->setForcedToplevelStateForTesting(GDK_TOPLEVEL_STATE_FOCUSED);
        mc()->setForcedToplevelStateForTesting(std::nullopt);
    }));
    drainMainContext();

    const gint64 t0 = g_get_monotonic_time();
    ASSERT_TRUE(mc()->advanceForTesting(t0 + HELD_FRAME_US * 3 / 2));
    drainMainContext();
    {
        const RenderedImage restored = renderCanvas(1);
        const auto orig = pageOriginInWidget(0);
        const ColorU8 leftPx = restored.rgb(orig.x + 55, orig.y + 55);
        EXPECT_GT(leftPx.red, 230U) << "Frame 0 must not ghost after minimize/restore during pending rerender";
        EXPECT_GT(leftPx.green, 230U);
        EXPECT_GT(leftPx.blue, 230U);
    }

    // 4. Export / Print / PreviewJob path (DocumentView without mediaOverrides) MUST still render Frame 0
    //    even while MediaAnimationController GPU overlay is active on Frame 1!
    {
        xoj::util::CairoSurfaceSPtr exportSurf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 200),
                                               xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(exportSurf.get()), xoj::util::adopt);
        DocumentView exportView;
        std::shared_lock<Document> docLock(*control->getDocument());
        exportView.drawPage(page0, cr.get(), true, xoj::view::BACKGROUND_WITHOUT_PDF);
        docLock.unlock();
        cairo_surface_flush(exportSurf.get());

        const auto* row55 = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(exportSurf.get()) +
                                                              55 * cairo_image_surface_get_stride(exportSurf.get()));
        const uint32_t pxLeft = row55[55];
        const uint32_t pxRight = row55[95];
        const uint8_t leftR = (pxLeft >> 16) & 0xFFU;
        const uint8_t leftB = pxLeft & 0xFFU;
        const uint8_t rightR = (pxRight >> 16) & 0xFFU;
        const uint8_t rightB = pxRight & 0xFFU;
        EXPECT_GT(leftR, 220U) << "Export DocumentView must render static Frame 0 RED left half";
        EXPECT_LT(leftB, 30U);
        EXPECT_GT(rightR, 230U) << "Export DocumentView must render Frame 0 transparent right half (white bg)";
        EXPECT_GT(rightB, 230U);
    }
}

}  // namespace
