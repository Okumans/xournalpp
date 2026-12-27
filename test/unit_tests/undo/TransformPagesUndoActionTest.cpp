/*
 * Xournal++
 *
 * Undoing and redoing the resizing and turning of pages. What would be saved has to be the same as before, to the last
 * digit, however the steps follow each other.
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <cairo-pdf.h>
#include <cairo.h>
#include <config-test.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtest/gtest.h>
#include <zip.h>
#include <zlib.h>

#include "control/Control.h"
#include "control/OutputSource.h"
#include "control/pages/PageController.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/GladeSearchpath.h"
#include "model/BackgroundImage.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/LineStyle.h"
#include "model/PageOverview.h"
#include "model/PageTransform.h"
#include "model/PageType.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "pdf/base/XojPdfDocument.h"
#include "pdf/base/XojPdfExport.h"
#include "pdf/base/XojPdfExportFactory.h"
#include "pdf/base/XojPdfPage.h"
#include "undo/TransformPagesUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "view/DocumentView.h"

#include "DocumentEdit.h"
#include "SpeedLimit.h"
#include "config-features.h"
#include "filesystem.h"

using xoj::PageChange;
using xoj::PageOverview;
using Fit = PageChange::Fit;

namespace {

struct TempFile {
    fs::path path;
    explicit TempFile(const char* name): path(fs::temp_directory_path() / name) { remove(); }
    ~TempFile() { remove(); }
    void remove() {
        std::error_code ec;
        fs::remove(path, ec);
    }
};

/// Pages of 200 x 300, each with a square and a word
void writePdf(const fs::path& path, size_t pages) {
    cairo_surface_t* surface = cairo_pdf_surface_create(path.string().c_str(), 200, 300);
    cairo_t* cr = cairo_create(surface);
    for (size_t i = 0; i < pages; ++i) {
        cairo_set_source_rgb(cr, 1, 0, 0);
        cairo_rectangle(cr, 10, 10, 40, 40);
        cairo_fill(cr);
        cairo_move_to(cr, 20, 100);
        cairo_show_text(cr, ("Word" + std::to_string(i)).c_str());
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

std::unique_ptr<Stroke> makeStroke(double offset = 0) {
    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(1.41);
    stroke->addPoint(Point(12.1 + offset, 13.7, 0.83));
    stroke->addPoint(Point(48.3 + offset, 59.9, 1.27));
    stroke->addPoint(Point(51.7 + offset, 71.3, 0.31));
    return stroke;
}

/// Text and strokes with and without pressure and dashes
void annotate(XojPage& page) {
    Layer* layer = page.getLayers().front();
    layer->addElement(xoj::test::writeTo(*layer), makeStroke());
    auto dashed = std::make_unique<Stroke>();
    dashed->setWidth(2.26);
    dashed->addPoint(Point(5.5, 80.1));
    dashed->addPoint(Point(77.7, 80.3));
    LineStyle dashes;
    dashes.setDashes({6.0, 3.0});
    dashed->setLineStyle(dashes);
    layer->addElement(xoj::test::writeTo(*layer), std::move(dashed));
    auto text = std::make_unique<Text>();
    text->setText("A note");
    text->move(30.3, 20.7);
    layer->addElement(xoj::test::writeTo(*layer), std::move(text));
}

BackgroundImage makeImage(int width, int height) {
    TempFile png("xopp_test_transform_image.png");
    GdkPixbuf* raw = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, width, height);
    gdk_pixbuf_fill(raw, 0x336699FF);
    EXPECT_TRUE(gdk_pixbuf_save(raw, png.path.string().c_str(), "png", nullptr, nullptr));
    g_object_unref(raw);
    BackgroundImage img;
    GError* err = nullptr;
    img.loadFile(png.path, &err);
    EXPECT_EQ(err, nullptr);
    img.setAttach(true);
    return img;
}

std::string readContent(const fs::path& path) {
    int err = 0;
    if (zip_t* zip = zip_open(path.string().c_str(), ZIP_RDONLY, &err)) {
        std::string res;
        zip_stat_t st{};
        if (zip_stat(zip, "content.xml", 0, &st) == 0) {
            res.resize(st.size);
            zip_file_t* file = zip_fopen(zip, "content.xml", 0);
            EXPECT_EQ(zip_fread(file, res.data(), res.size()), static_cast<zip_int64_t>(res.size()));
            zip_fclose(file);
        }
        zip_discard(zip);
        return res;
    }
    std::string res;
    gzFile file = gzopen(path.string().c_str(), "rb");
    char buffer[4096];
    for (int n = 0; (n = gzread(file, buffer, sizeof(buffer))) > 0;) {
        res.append(buffer, static_cast<size_t>(n));
    }
    gzclose(file);
    return res;
}

struct Notebook {
    GladeSearchpath paths;
    std::unique_ptr<Control> control;

    Notebook() {
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        control = std::make_unique<Control>(nullptr, &paths);
    }

    Document& doc() const { return *control->getDocument(); }
    XojPage& page(size_t i) const { return *doc().getPage(i); }
    UndoRedoHandler& history() const { return *control->getUndoRedoHandler(); }

    void addPlainPage(double width, double height) const {
        auto page = std::make_shared<XojPage>(width, height);
        annotate(*page);
        doc().addPage(xoj::test::writeTo(doc()), page);
    }
    void addImagePage() const {
        auto page = std::make_shared<XojPage>(120.0, 90.0);
        page->setBackgroundImage(xoj::test::writeTo(*page), makeImage(60, 45));
        page->setBackgroundType(xoj::test::writeTo(*page), PageType{PageTypeFormat::Image});
        annotate(*page);
        doc().addPage(xoj::test::writeTo(doc()), page);
    }
    /// Rectangles, ellipses and lines, with labels, dashes and bound ends
    void addShapes() const {
        LoadHandler loader;
        auto shapes = loader.loadDocument(GET_TESTFILE(u8"shapes-v7.xopp"));
        ASSERT_TRUE(shapes);
        for (size_t i = 0; i < shapes->getPageCount(); ++i) {
            doc().addPage(xoj::test::writeTo(doc()), std::make_shared<XojPage>(*shapes->getPage(i)));
        }
    }
    void addPdf(size_t pages) const {
        TempFile pdf("xopp_test_transform_undo.pdf");
        writePdf(pdf.path, pages);
        ASSERT_TRUE(doc().readPdf(pdf.path, true, true));
        for (size_t i = 0; i < pages; ++i) {
            annotate(page(i));
        }
    }

    /// What there is to save: the content of the notebook, and the PDF with it
    std::pair<std::string, std::string> state() const {
        TempFile file("xopp_test_transform_undo.xopp");
        SaveHandler saver;
        saver.prepareSave(&doc(), file.path);
        saver.saveTo(file.path);
        EXPECT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();
        const auto bytes = doc().getPdfBytes();
        return {readContent(file.path), bytes ? *bytes : std::string()};
    }

    void transform(std::vector<size_t> pages, const PageChange& change) const {
        control->getPageController().transformPages(pages, change);
    }
};

PageChange resizedTo(double width, double height, Fit fit, int degrees = 0, bool annotations = true) {
    PageChange change;
    change.size = xoj::PageSize{width, height};
    change.fit = fit;
    change.degreesCW = degrees;
    change.annotations = annotations;
    return change;
}

/// Does all steps, undoes all, does all again, and undoes them: every state has to come back exactly
void checkSteps(const Notebook& n, const std::vector<std::function<void()>>& steps) {
    std::vector<std::pair<std::string, std::string>> states{n.state()};
    ASSERT_FALSE(states[0].first.empty());
    for (const auto& step: steps) {
        step();
        states.push_back(n.state());
        EXPECT_TRUE(states.back() != states[states.size() - 2]) << "a step has to change something";
    }
    const auto expect = [&](size_t i, const char* how) {
        const auto [content, pdf] = n.state();
        EXPECT_EQ(content, states[i].first) << how << " to state " << i;
        EXPECT_TRUE(pdf == states[i].second) << how << " to state " << i << ": the PDF is another one";
    };
    for (int round = 0; round < 2; ++round) {
        for (size_t i = steps.size(); i-- > 0;) {
            ASSERT_TRUE(n.history().canUndo());
            n.history().undo();
            expect(i, "undone");
        }
        EXPECT_FALSE(n.history().canUndo()) << "every step is one step";
        for (size_t i = 1; i <= steps.size(); ++i) {
            ASSERT_TRUE(n.history().canRedo());
            n.history().redo();
            expect(i, "redone");
        }
    }
}

const Element* elementOf(const XojPage& page, size_t index) {
    return page.getLayersView().front()->getElementsView()[index];
}

}  // namespace

TEST(TransformPagesUndoAction, PlainAndImagePagesComeBackExactly) {
    Notebook n;
    n.addPlainPage(200, 300);
    n.addImagePage();
    n.addShapes();
    std::vector<size_t> all;
    for (size_t i = 0; i < n.doc().getPageCount(); ++i) {
        all.push_back(i);
    }
    checkSteps(n, {[&] { n.transform(all, resizedTo(333.3, 471.7, Fit::SCALE)); },
                   [&] { n.transform(all, resizedTo(150, 100, Fit::SCALE, 90)); },
                   [&] { n.control->getPageController().rotatePages(all, 270); },
                   [&] { n.transform({0}, resizedTo(70, 80, Fit::KEEP)); },
                   [&] { n.transform(all, resizedTo(400, 410, Fit::SCALE, 180, false)); }});
}

TEST(TransformPagesUndoAction, AnnotationsScaleWithTheirWidths) {
    Notebook n;
    n.addPlainPage(200, 300);
    n.transform({0}, resizedTo(400, 600, Fit::SCALE));
    const auto* stroke = dynamic_cast<const Stroke*>(elementOf(n.page(0), 0));
    ASSERT_TRUE(stroke);
    EXPECT_NEAR(stroke->getPoint(0).x, 24.2, 1e-9);
    EXPECT_NEAR(stroke->getPoint(0).z, 1.66, 1e-9);
    EXPECT_NEAR(stroke->getWidth(), 2.82, 1e-9);
    const auto* dashed = dynamic_cast<const Stroke*>(elementOf(n.page(0), 1));
    ASSERT_TRUE(dashed);
    EXPECT_NEAR(dashed->getWidth(), 4.52, 1e-9);
    ASSERT_EQ(dashed->getLineStyle().getDashes().size(), 2U);
    EXPECT_NEAR(dashed->getLineStyle().getDashes()[0], 12.0, 1e-9);
}

TEST(TransformPagesUndoAction, BoundArrowsStayAtTheirTargets) {
    Notebook n;
    n.addShapes();
    n.transform({0}, resizedTo(300, 300, Fit::SCALE, 90));
    // Loading routes bound arrows anew: nothing may be left to do
    Layer* layer = n.page(0).getLayers().front();
    const xoj::shape::LayerBindingTargets targets(*layer);
    EXPECT_TRUE(xoj::shape::rerouteBindings(*layer, targets).empty());
}

TEST(TransformPagesUndoAction, NotesCanStayWhileThePaperTurns) {
    Notebook n;
    n.addPlainPage(200, 300);
    PageChange turn;
    turn.degreesCW = 90;
    turn.annotations = false;
    checkSteps(n, {[&] { n.transform({0}, turn); }});  // Ends with the page turned
    EXPECT_DOUBLE_EQ(n.page(0).getWidth(), 300);
    EXPECT_DOUBLE_EQ(n.page(0).getHeight(), 200);
    const auto* stroke = dynamic_cast<const Stroke*>(elementOf(n.page(0), 0));
    ASSERT_TRUE(stroke);
    EXPECT_DOUBLE_EQ(stroke->getPoint(0).x, 12.1);
    EXPECT_DOUBLE_EQ(stroke->getPoint(0).y, 13.7);
    EXPECT_DOUBLE_EQ(stroke->getWidth(), 1.41);
}

TEST(TransformPagesUndoAction, NothingToDoLeavesNoStep) {
    Notebook n;
    n.addPlainPage(200, 300);
    n.transform({0}, resizedTo(200, 300, Fit::SCALE));
    n.transform({0}, {});
    EXPECT_FALSE(n.history().canUndo());
}

TEST(TransformPagesUndoAction, TheOverviewTellsWhatIsLost) {
    Notebook n;
    n.addPlainPage(200, 300);
    n.addImagePage();
    const auto pages = PageOverview::of(n.doc());
    ASSERT_EQ(pages.size(), 2U);
    EXPECT_TRUE(pages[0].annotated);
    EXPECT_FALSE(pages[0].losesAnnotations({}));
    EXPECT_TRUE(pages[0].losesAnnotations(resizedTo(50, 50, Fit::KEEP)));
    EXPECT_FALSE(pages[0].losesAnnotations(resizedTo(50, 50, Fit::SCALE)));
    EXPECT_TRUE(pages[0].losesAnnotations(resizedTo(50, 50, Fit::SCALE, 0, false)));
    EXPECT_FALSE(pages[0].cutsBackground(resizedTo(50, 50, Fit::KEEP))) << "a pattern has no content";
    EXPECT_TRUE(pages[1].cutsBackground(resizedTo(50, 50, Fit::KEEP)));
    EXPECT_FALSE(pages[1].cutsBackground(resizedTo(500, 500, Fit::KEEP)));
}

#ifdef ENABLE_QPDF
TEST(TransformPagesUndoAction, PdfPagesComeBackExactly) {
    Notebook n;
    n.addPdf(3);
    // Pages 0 and 3 show the same PDF page
    n.doc().addPage(xoj::test::writeTo(n.doc()), std::make_shared<XojPage>(n.page(0)));
    n.addPlainPage(100, 50);
    for (const bool annotations: {true, false}) {
        SCOPED_TRACE(annotations);
        n.history().clearContents();
        checkSteps(n, {[&] { n.transform({0}, resizedTo(400, 420, Fit::SCALE, 0, annotations)); },
                       [&] { n.transform({0, 1, 4}, resizedTo(90, 120, Fit::KEEP, 90, annotations)); },
                       [&] { n.control->getPageController().rotatePages({0, 3}, 90); },
                       [&] { n.transform({0, 1, 2, 3, 4}, resizedTo(210, 297, Fit::SCALE, 180, annotations)); }});
    }
}

TEST(TransformPagesUndoAction, WorksTogetherWithInsertedPages) {
    Notebook n;
    n.addPdf(2);
    TempFile pdf("xopp_test_transform_insert.pdf");
    writePdf(pdf.path, 2);
    checkSteps(n, {[&] { EXPECT_EQ(n.control->getPageController().insertPdfPages(pdf.path, {1, 0}, 1), ""); },
                   [&] { n.transform({0, 1}, resizedTo(400, 420, Fit::SCALE)); },
                   [&] { EXPECT_EQ(n.control->getPageController().insertPdfPages(pdf.path, {0}, 0), ""); },
                   [&] { n.transform({0, 2}, resizedTo(100, 100, Fit::KEEP, 270)); }});
}

TEST(TransformPagesUndoAction, ExportAndPrintShowTheResizedPage) {
    Notebook n;
    n.addPdf(1);
    n.transform({0}, resizedTo(500, 400, Fit::SCALE, 90));
    const auto change = resizedTo(500, 400, Fit::SCALE, 90);
    const auto t = change.forPage({200, 300});
    const auto square = t.apply(xoj::util::Point<double>{45, 15});    // Away from the annotations
    const auto beside = t.apply(xoj::util::Point<double>{190, 290});  // Neither the one nor the other
    const auto stroke = t.apply(xoj::util::Point<double>{60, 80.2});  // A dash

    using Colors = std::vector<bool>;  // Whether there is red, green and blue
    const auto look = [](const std::function<void(cairo_t*)>& draw, xoj::util::Point<double> p) {
        cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1, 1);
        cairo_t* cr = cairo_create(surface);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_paint(cr);
        cairo_translate(cr, -p.x + 0.5, -p.y + 0.5);
        draw(cr);
        cairo_destroy(cr);
        cairo_surface_flush(surface);
        const unsigned char* pixel = cairo_image_surface_get_data(surface);
        Colors res{pixel[2] > 128, pixel[1] > 128, pixel[0] > 128};
        cairo_surface_destroy(surface);
        return res;
    };
    const auto check = [&](const char* what, const std::function<void(cairo_t*)>& draw) {
        SCOPED_TRACE(what);
        EXPECT_EQ(look(draw, square), (Colors{true, false, false}));
        EXPECT_EQ(look(draw, beside), (Colors{true, true, true}));
        EXPECT_EQ(look(draw, stroke), (Colors{false, false, false}));
    };

    // As PrintHandler does
    check("print", [&](cairo_t* cr) {
        n.doc().getPdfPage(0)->renderForPrinting(cr);
        DocumentView view;
        view.drawPage(
                n.doc().getPage(0), cr, true,
                {xoj::view::HIDE_PDF_BACKGROUND, xoj::view::SHOW_IMAGE_BACKGROUND, xoj::view::SHOW_RULING_BACKGROUND});
    });
    for (const auto backend: {PdfExportBackend::QPDF, PdfExportBackend::CAIRO}) {
        TempFile file("xopp_test_transform_export.pdf");
        auto exporter = XojPdfExportFactory::createExport(OutputSource::headless(n.doc()), nullptr, backend);
        ASSERT_TRUE(exporter);
        ASSERT_TRUE(exporter->createPdf(file.path, false)) << exporter->getLastError();
        XojPdfDocument pdf;
        ASSERT_TRUE(pdf.load(file.path, "", nullptr));
        EXPECT_NEAR(pdf.getPage(0)->getWidth(), 500, 0.1);
        EXPECT_NEAR(pdf.getPage(0)->getHeight(), 400, 0.1);
        check("export", [&](cairo_t* cr) { pdf.getPage(0)->render(cr); });
    }
}

TEST(TransformPagesUndoAction, ManyPagesTakeNoTime) {
    constexpr size_t COUNT = 500;
    Notebook n;
    n.addPdf(COUNT);
    std::vector<size_t> all(COUNT);
    for (size_t i = 0; i < COUNT; ++i) {
        all[i] = i;
    }
    const auto before = n.state();
    const auto measure = [](auto&& f) {
        const auto start = std::chrono::steady_clock::now();
        f();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    };
    const double done = measure([&] { n.transform(all, resizedTo(400, 420, Fit::SCALE, 90)); });
    const double undone = measure([&] { n.history().undo(); });
    const double redone = measure([&] { n.history().redo(); });
    RecordProperty("seconds", std::to_string(done));
    printf("500 pages: done in %.2f s, undone in %.2f s, redone in %.2f s\n", done, undone, redone);
    EXPECT_DOUBLE_EQ(n.page(COUNT - 1).getWidth(), 400);
    if (xoj::test::SPEED_LIMITS) {
        EXPECT_LT(done, 20.0);
    }
    n.history().undo();
    EXPECT_TRUE(n.state() == before);
}
#endif
