/*
 * Xournal++
 *
 * What a page looks like while a text box or the label of a shape is edited: the canvas leaves out what the editor
 * draws, and everything else does not
 *
 * The scheduler is stopped, and the test runs the render job itself: it processes exactly what the page view asked
 * for, so a change which asks for nothing leaves the old picture.
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <utility>

#include <cairo.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "../TextEditorTestPeer.h"
#include "control/OutputSource.h"
#include "control/UndoRedoController.h"
#include "control/jobs/RenderJob.h"
#include "model/DocumentWrite.h"
#include "model/LinkTarget.h"
#include "model/Shape.h"
#include "model/Text.h"
#include "undo/UndoRedoHandler.h"
#include "util/Rectangle.h"
#include "view/DocumentView.h"

#include "ToolFixture.h"

namespace {

using Box = xoj::util::Rectangle<double>;

class OpenEditorPicture: public ::testing::TestWithParam<double>, protected ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        if (HasFatalFailure()) {
            return;
        }
        control->getScheduler()->stop();
        zoom = GetParam();
        control->getZoomControl()->setZoom(zoom);
        pump();
        ASSERT_EQ(control->getZoomControl()->getZoom(), zoom);
        choose(TOOL_TEXT);
    }
    void TearDown() override { tearDown(); }

    Text* addText(const char* content) {
        auto text = std::make_unique<Text>();
        text->setFont(XojFont("Sans", 20));
        text->setColor(Color(0xff000000U));
        text->setText(content);
        text->move(100, 200);
        Text* raw = text.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(text)); });
        page->firePageChanged();
        return raw;
    }

    /// A rectangle with a label in its middle, far from its outline
    Shape* addLabelledShape() {
        auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{200, 350}, 200, 100, 0}, Color(0xff000000U), {});
        auto label = std::make_unique<Text>();
        label->setFont(XojFont("Sans", 20));
        label->setColor(Color(0xff000000U));
        label->setText("label words");
        label->setLinkRange(0, 5, std::make_shared<UrlTarget>("https://example.org"));
        shape->setLabel(std::move(label));
        Shape* raw = shape.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(shape)); });
        page->firePageChanged();
        return raw;
    }

    void openText(const Box& box) {
        view->startText(box.x + 3, box.y + box.height / 2);
        ASSERT_NE(view->getTextEditor(), nullptr);
        view->getTextEditor()->mouseReleased();
    }
    void openLabel(const Shape* s) {
        ASSERT_TRUE(view->startShapeLabel(s->getElementId(), 200, 350));
        ASSERT_NE(view->getTextEditor(), nullptr);
    }
    void closeEditor() { view->endText(); }

    /// Runs what the page view asked the render job for
    void render() {
        auto* job = new RenderJob(view);
        job->run();
        job->unref();
        pump();
    }
    /// The page as it is shown once, so that later only changes are asked for
    void show() {
        view->rerenderPage();
        render();
    }

    /// Pixels of the page buffer in this area of the page which are not the white of the paper
    int ink(const Box& area) {
        const int w = static_cast<int>(area.width * zoom);
        const int h = static_cast<int>(area.height * zoom);
        cairo_surface_t* img = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
        cairo_t* cr = cairo_create(img);
        EXPECT_TRUE(view->sampleBufferPixels(cr, area.x * zoom, area.y * zoom, zoom));
        cairo_destroy(cr);
        const int n = countInk(img);
        cairo_surface_destroy(img);
        return n;
    }
    /// The same of the page as a thumbnail, a print preview or a preview of a page draws it
    int inkOfThumbnail(const PageRef& p, const Box& area) {
        cairo_surface_t* img = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, static_cast<int>(area.width),
                                                          static_cast<int>(area.height));
        cairo_t* cr = cairo_create(img);
        cairo_translate(cr, -area.x, -area.y);
        DocumentView docView;
        docView.drawPage(p, cr, true, xoj::view::BACKGROUND_FORCE_PAINT_BACKGROUND_COLOR_ONLY);
        cairo_destroy(cr);
        const int n = countInk(img);
        cairo_surface_destroy(img);
        return n;
    }
    static int countInk(cairo_surface_t* img) {
        cairo_surface_flush(img);
        const unsigned char* data = cairo_image_surface_get_data(img);
        const int stride = cairo_image_surface_get_stride(img);
        int n = 0;
        for (int y = 0; y < cairo_image_surface_get_height(img); ++y) {
            for (int x = 0; x < cairo_image_surface_get_width(img); ++x) {
                const unsigned char* px = data + y * stride + 4 * x;  // BGRA, premultiplied
                if (px[3] > 0 && (px[0] < 200 || px[1] < 200 || px[2] < 200)) {
                    ++n;
                }
            }
        }
        return n;
    }

    static Box around(const Element* e) {
        const auto b = e->getBoundingBox();
        return {b.x - 2, b.y - 2, b.width + 4, b.height + 6};
    }
    /// Where the label is, clear of the outline of the shape
    static Box labelArea() { return {130, 320, 140, 60}; }

    double zoom = 1.0;
};

TEST_P(OpenEditorPicture, anEditedTextIsNotOnThePageUntilTheEditorCloses) {
    Text* text = addText("see here or there");
    text->setLinkRange(4, 8, std::make_shared<UrlTarget>("https://example.org"));
    const Box area = around(text);
    const Box box = text->getBoundingBox();
    show();
    const int shown = ink(area);
    ASSERT_GT(shown, 50);

    openText(box);
    render();
    EXPECT_EQ(ink(area), 0) << "neither the text nor the line under its link";

    closeEditor();
    render();
    EXPECT_EQ(ink(area), shown) << "unchanged";
}

TEST_P(OpenEditorPicture, anEditedTextWithAWholeLinkHasNoMark) {
    Text* text = addText("linked");
    text->setLink(std::make_shared<UrlTarget>("https://example.org"));
    const Box area = around(text);
    const Box box = text->getBoundingBox();
    show();
    ASSERT_GT(ink(area), 50);

    openText(box);
    render();
    EXPECT_EQ(ink(area), 0);
}

TEST_P(OpenEditorPicture, aCommittedTextStaysHidden) {
    Text* text = addText("old");
    const Box area{95, 195, 200, 40};
    const Box box = text->getBoundingBox();
    show();
    openText(box);
    render();
    TextEditorTestPeer::commitString(view->getTextEditor(), "new ");
    view->getTextEditor()->commit();  // writes another element to the layer, and stays open
    render();
    EXPECT_EQ(ink(area), 0);

    closeEditor();
    render();
    EXPECT_GT(ink(area), 50);
}

TEST_P(OpenEditorPicture, anEmptiedTextIsDrawnAgainAfterUndo) {
    Text* text = addText("abc");
    const Box area = around(text);
    const Box box = text->getBoundingBox();
    show();
    const int shown = ink(area);
    openText(box);
    render();
    TextEditorTestPeer::selectAll(view->getTextEditor());
    TextEditorTestPeer::backspace(view->getTextEditor());
    closeEditor();
    render();
    EXPECT_EQ(ink(area), 0);

    UndoRedoController::undo(control.get());
    render();
    EXPECT_EQ(ink(area), shown);
}

TEST_P(OpenEditorPicture, undoWithAnOpenEditorShowsTheText) {
    Text* text = addText("abc");
    const Box area = around(text);
    const Box box = text->getBoundingBox();
    show();
    const int shown = ink(area);
    openText(box);
    render();
    TextEditorTestPeer::commitString(view->getTextEditor(), "x");
    UndoRedoController::undo(control.get());  // closes the editor first, which writes the change
    render();
    EXPECT_EQ(ink(area), shown);
}

TEST_P(OpenEditorPicture, anEditedLabelIsNotOnThePageButItsShapeIs) {
    Shape* shape = addLabelledShape();
    const Box outline{95, 295, 210, 12};
    show();
    const int shown = ink(labelArea());
    const int outlineShown = ink(outline);
    ASSERT_GT(shown, 50);
    ASSERT_GT(outlineShown, 50);

    openLabel(shape);
    render();
    EXPECT_EQ(ink(labelArea()), 0) << "neither the label nor the line under its link";
    EXPECT_EQ(ink(outline), outlineShown);

    closeEditor();
    render();
    EXPECT_EQ(ink(labelArea()), shown);
}

TEST_P(OpenEditorPicture, linksOfTheEditedTextAreDead) {
    Text* text = addText("see here or there");
    text->setLink(std::make_shared<UrlTarget>("https://example.org"));
    const Box box = text->getBoundingBox();
    const auto p = pos((box.x + box.width / 2) * zoom, (box.y + box.height / 2) * zoom, GDK_CONTROL_MASK);
    choose(TOOL_HAND);
    show();
    ASSERT_TRUE(PageViewTestPeer::linkAt(view, p).has_value());

    choose(TOOL_TEXT);
    openText(box);
    EXPECT_FALSE(PageViewTestPeer::linkAt(view, pos(p.x, p.y)).has_value()) << "a plain click places the cursor";
}

// Everything which draws the page without being the canvas shows the document
TEST_P(OpenEditorPicture, thumbnailsShowTheDocument) {
    Text* text = addText("abc");
    const Box area = around(text);
    const Box box = text->getBoundingBox();
    const int shown = inkOfThumbnail(page, area);
    ASSERT_GT(shown, 50);
    openText(box);
    TextEditorTestPeer::commitString(view->getTextEditor(), "typed");
    EXPECT_EQ(inkOfThumbnail(page, area), shown) << "the text as it was, not a gap";
}

TEST_P(OpenEditorPicture, thumbnailsShowTheLabel) {
    Shape* shape = addLabelledShape();
    const int shown = inkOfThumbnail(page, labelArea());
    ASSERT_GT(shown, 50);
    openLabel(shape);
    EXPECT_EQ(inkOfThumbnail(page, labelArea()), shown);
}

TEST_P(OpenEditorPicture, whatIsWrittenOutHasTheTextAndTheLabel) {
    Text* text = addText("abc");
    Shape* shape = addLabelledShape();
    const Box area = around(text);
    const Box box = text->getBoundingBox();
    const int textShown = inkOfThumbnail(page, area);
    const int labelShown = inkOfThumbnail(page, labelArea());

    openText(box);
    auto output = control->handToOutput();
    EXPECT_EQ(inkOfThumbnail(output.document()->getPage(0), area), textShown);
    closeEditor();

    openLabel(shape);
    output = control->handToOutput();
    EXPECT_EQ(inkOfThumbnail(output.document()->getPage(0), labelArea()), labelShown);
}

INSTANTIATE_TEST_SUITE_P(Zooms, OpenEditorPicture, ::testing::Values(1.0, 2.0));

}  // namespace
