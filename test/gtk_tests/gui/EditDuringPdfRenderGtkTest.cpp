/*
 * Xournal++
 *
 * GTK tests: a page of a PDF can take seconds to render. Whoever edits the page meanwhile does not wait for it, and
 * the canvas shows the right picture afterwards.
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <string>

#include "../CanvasPicture.h"
#include "../PageViewTestPeer.h"
#include "../TextEditorTestPeer.h"
#include "../control/ToolFixture.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ToolHandler.h"
#include "control/settings/RecolorParameters.h"
#include "gui/sidebar/BuiltInTabs.h"
#include "gui/sidebar/Sidebar.h"
#include "model/PageType.h"
#include "undo/UndoRedoHandler.h"

#include "PdfLibraryHold.h"
#include "WaitFor.h"

namespace {
using xoj::test::waitFor;

/// Who renders the page of the PDF meanwhile
enum class Renders { CANVAS, PREVIEW };

class EditDuringPdfRenderGtkTest: public ::testing::TestWithParam<Renders>, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        drawPdf = [](cairo_t* cr) {
            for (int i = 0; i < 38; ++i) {
                cairo_move_to(cr, 20, 25 + i * 21);
                cairo_show_text(cr, "Words from one side of the page to the other");
            }
        };
        setUp([](Settings& settings) { settings.setRecolorParameters(RecolorParameters{}); });
        pdfPage = control->getDocument()->getPdfPage(0);
        control->setShowSidebar(false);
        addStroke(200);
        settle();
    }
    void TearDown() override {
        if (control) {
            library.reset();
            tearDown();
        }
    }

    GtkWidget* canvas() const { return xournal->getWidget(); }

    void settle() {
        EXPECT_TRUE(waitFor(
                [this] {
                    canvasPicture(canvas());
                    return PageViewTestPeer::isIdle(view) && PageViewTestPeer::bufferZoom(view) == xournal->getZoom();
                },
                10));
    }

    /// A job is at the PDF, and stays there until the library is let go
    void startRender() {
        control->getScheduler()->stop();
        if (GetParam() == Renders::CANVAS) {
            xournal->recreatePdfCache();
            view->rerenderPage();
        } else {
            control->setShowSidebar(true);
            control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
            xoj::test::runMainLoop(400);  // The sidebar slides in
        }
        library = std::make_unique<xoj::test::PdfLibraryHold>(pdfPage);
        control->getScheduler()->start();
        g_usleep(100000);
        ASSERT_TRUE(jobIsRunning()) << "tests nothing";
    }
    bool jobIsRunning() {
        if (!running.valid()) {
            // Waits for a job which runs
            running = std::async(std::launch::async, [this] { control->getScheduler()->finishTask(); });
        }
        return running.wait_for(std::chrono::milliseconds(20)) == std::future_status::timeout;
    }

    void editDuringRender(const std::function<void()>& change) {
        startRender();
        if (HasFatalFailure()) {
            return;
        }
        change();
        EXPECT_TRUE(library->isHeld()) << "the edit has waited for the PDF";
        EXPECT_TRUE(jobIsRunning()) << "tests nothing";
        library->release();
        running.wait();
        settle();
        const Picture shown = canvasPicture(canvas());
        view->rerenderPage();
        settle();
        EXPECT_EQ(differingPixels(shown, canvasPicture(canvas()), 17), 0U);
    }

    void gesture(double x1, double y1, double x2, double y2) {
        view->onButtonPressEvent(pos(x1, y1));
        view->onMotionNotifyEvent(pos((x1 + x2) / 2, (y1 + y2) / 2));
        view->onMotionNotifyEvent(pos(x2, y2));
        view->onButtonReleaseEvent(pos(x2, y2));
    }

    XojPdfPageSPtr pdfPage;
    std::unique_ptr<xoj::test::PdfLibraryHold> library;
    std::future<void> running;
};

TEST_P(EditDuringPdfRenderGtkTest, finishAStroke) {
    choose(TOOL_PEN);
    editDuringRender([this] {
        gesture(60, 300, 250, 340);
        EXPECT_EQ(elementCount(), 2U);
    });
}

TEST_P(EditDuringPdfRenderGtkTest, erase) {
    choose(TOOL_ERASER);
    control->getToolHandler()->setEraserType(ERASER_TYPE_DELETE_STROKE);
    editDuringRender([this] {
        gesture(100, 180, 100, 220);
        EXPECT_EQ(elementCount(), 0U);
    });
}

TEST_P(EditDuringPdfRenderGtkTest, undoAndRedo) {
    choose(TOOL_PEN);
    gesture(60, 300, 250, 340);
    gesture(60, 400, 250, 440);
    settle();
    editDuringRender([this] {
        auto* undo = control->getUndoRedoHandler();
        undo->undo();
        undo->undo();
        EXPECT_EQ(elementCount(), 1U);
        undo->redo();
        EXPECT_EQ(elementCount(), 2U);
    });
}

TEST_P(EditDuringPdfRenderGtkTest, type) {
    choose(TOOL_TEXT);
    editDuringRender([this] {
        view->onButtonPressEvent(pos(100, 300));
        view->onButtonReleaseEvent(pos(100, 300));
        ASSERT_NE(view->getTextEditor(), nullptr);
        TextEditorTestPeer::commitString(view->getTextEditor(), "typed");
        xournal->endTextAllPages();
        EXPECT_EQ(elementCount(), 2U);
    });
}

TEST_P(EditDuringPdfRenderGtkTest, changeTheBackground) {
    editDuringRender([this] {
        control->getPageBackgroundChangeController()->changeBackground({page}, PageType("lined"));
        EXPECT_FALSE(page->getBackgroundType().isPdfPage());
    });
}

/// Each of them asks for its place again: the PDF under it is there from the render before
TEST_P(EditDuringPdfRenderGtkTest, strokesNeedNoOtherRenderOfThePdf) {
    choose(TOOL_PEN);
    startRender();
    gesture(60, 300, 250, 340);
    gesture(60, 400, 250, 440);
    library->release();
    running.wait();
    settle();

    xoj::test::PdfLibraryHold again(pdfPage);
    gesture(60, 500, 250, 540);
    control->getUndoRedoHandler()->undo();
    settle();
    xoj::test::runMainLoop(100);  // The preview follows
    control->getScheduler()->finishTask();
    EXPECT_TRUE(again.isHeld()) << "a stroke has let the PDF be rendered anew";
}

INSTANTIATE_TEST_SUITE_P(, EditDuringPdfRenderGtkTest, ::testing::Values(Renders::CANVAS, Renders::PREVIEW),
                         [](const auto& info) { return info.param == Renders::CANVAS ? "canvas" : "preview"; });

}  // namespace
