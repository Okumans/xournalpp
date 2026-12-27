/*
 * Xournal++
 *
 * The canvas takes input while a document is exported: exporting reads the document under its lock and never changes
 * it.
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <cstring>
#include <functional>
#include <future>
#include <memory>
#include <shared_mutex>
#include <string>
#include <vector>

#include <cairo-pdf.h>
#include <gtest/gtest.h>

#include "control/OutputSource.h"
#include "control/exportformat/PngExportFormat.h"
#include "control/jobs/ImageExport.h"
#include "control/jobs/ProgressListener.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "pdf/base/XojPdfExport.h"
#include "pdf/base/XojPdfExportFactory.h"

#include "DocumentEdit.h"
#include "config-features.h"  // for ENABLE_QPDF
#include "filesystem.h"

namespace {

std::unique_ptr<Stroke> makeStroke(double y) {
    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(1);
    stroke->addPoint(Point(10, y));
    stroke->addPoint(Point(200, y));
    return stroke;
}

/// Three layers, the second one hidden by the user
PageRef makePage() {
    auto page = std::make_shared<XojPage>(595, 842);
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), makeStroke(100));
    for (double y: {200.0, 300.0}) {
        auto* layer = new Layer();
        layer->addElement(xoj::test::writeTo(*layer), makeStroke(y));
        page->addLayer(xoj::test::writeTo(*page), layer);
    }
    page->getLayers()[1]->setVisible(xoj::test::writeTo(*page->getLayers()[1]), false);
    return page;
}

std::vector<bool> visibility(const PageRef& page) {
    std::vector<bool> visible;
    for (const Layer* layer: page->getLayersView()) {
        visible.push_back(layer->isVisible());
    }
    return visible;
}

/// Runs `onDraw` from inside the drawing of a page: the exporter warns there about a PDF background it cannot find
class DrawProbe {
public:
    explicit DrawProbe(std::function<void()> onDraw): onDraw(std::move(onDraw)) {
        previous = g_log_set_default_handler(&DrawProbe::handle, this);
    }
    ~DrawProbe() { g_log_set_default_handler(previous, nullptr); }

private:
    static void handle(const gchar* domain, GLogLevelFlags level, const gchar* message, gpointer self) {
        if (std::strstr(message, "missing PDF page")) {
            static_cast<DrawProbe*>(self)->onDraw();
        } else {
            g_log_default_handler(domain, level, message, nullptr);
        }
    }

    std::function<void()> onDraw;
    GLogFunc previous;
};

class ExportWhileEditingTest: public ::testing::Test {
protected:
    ExportWhileEditingTest(): doc(&handler) {
        dir = fs::temp_directory_path() / "xopp-export-while-editing";
        fs::create_directories(dir);
    }
    ~ExportWhileEditingTest() override { fs::remove_all(dir); }

    void addPage(PageRef page) {
        const DocumentWrite write(doc);
        doc.addPage(write, std::move(page));
    }

    /// From inside the drawing: can a writer, on another thread, take the document?
    bool writerCanLock() {
        return std::async(std::launch::async,
                          [this] {
                              const bool locked = doc.try_lock();
                              if (locked) {
                                  doc.unlock();
                              }
                              return locked;
                          })
                .get();
    }

    /// Exports a page whose PDF background is missing, and checks the document while it is drawn
    void checkPdfExport(bool progressive, const char* layerRange, size_t expectedPdfPages) {
        PageRef page = makePage();
        page->setBackgroundPdfPageNr(xoj::test::writeTo(*page), 7);
        addPage(page);
        const auto before = visibility(page);

        size_t drawn = 0;
        DrawProbe probe([&] {
            ++drawn;
            EXPECT_FALSE(writerCanLock()) << "PDF page " << drawn << " is drawn without the document lock";
            EXPECT_EQ(visibility(page), before) << "the export changed the layers of the document";
        });
        auto pdf = XojPdfExportFactory::createExport(OutputSource::headless(doc), nullptr);
        pdf->setLayerRange(layerRange);
        EXPECT_TRUE(pdf->createPdf(dir / "out.pdf", {{0, 0}}, progressive)) << pdf->getLastError();
        EXPECT_EQ(drawn, expectedPdfPages);
        EXPECT_EQ(visibility(page), before);
        EXPECT_TRUE(writerCanLock()) << "the export kept the lock";
    }

    DocumentHandler handler;
    Document doc;
    fs::path dir;
};

TEST_F(ExportWhileEditingTest, PdfPagesAreDrawnUnderTheLock) { checkPdfExport(false, nullptr, 1); }

TEST_F(ExportWhileEditingTest, ProgressiveLayersAreDrawnWithoutTouchingTheDocument) {
    checkPdfExport(true, nullptr, 3);
}

TEST_F(ExportWhileEditingTest, ProgressiveLayersWithALayerRange) { checkPdfExport(true, "1-2", 2); }

#ifdef ENABLE_QPDF
/// With a PDF background the export goes through QPdfExport, which also reads the pages to know what to draw
TEST_F(ExportWhileEditingTest, ExportOverAPdfBackgroundWaitsForAWriter) {
    const fs::path background = dir / "background.pdf";
    cairo_surface_t* surface = cairo_pdf_surface_create(background.string().c_str(), 595, 842);
    cairo_t* cr = cairo_create(surface);
    cairo_show_page(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    ASSERT_TRUE(doc.readPdf(background, /*initPages=*/true, false));
    doc.getPage(0)->getSelectedLayer()->addElement(xoj::test::writeTo(*doc.getPage(0)->getSelectedLayer()),
                                                   makeStroke(100));

    auto pdf = XojPdfExportFactory::createExport(OutputSource::headless(doc), nullptr);
    std::future<bool> result;
    {
        std::lock_guard writer(doc);
        result = std::async(std::launch::async, [&] { return pdf->createPdf(dir / "out.pdf", false); });
        EXPECT_EQ(result.wait_for(std::chrono::seconds(3)), std::future_status::timeout)
                << "the export read the document while a writer had it";
    }
    EXPECT_TRUE(result.get()) << pdf->getLastError();
}
#endif

class Listener: public DummyProgressListener {
public:
    std::function<void()> afterAPage;
    void setCurrentState(size_t) override {
        if (afterAPage) {
            afterAPage();
        }
    }
};

TEST_F(ExportWhileEditingTest, ImageExportSurvivesPagesThatDisappear) {
    for (int i = 0; i < 3; ++i) {
        addPage(makePage());
    }
    xoj::exporting::PngExportFormat format;
    const PageRangeVector range = {{0, 2}};  // ImageExport keeps a reference
    ImageExport image(OutputSource::headless(doc), dir / "img.png", format, EXPORT_BACKGROUND_ALL, range);
    Listener listener;
    listener.afterAPage = [this] {
        const DocumentWrite write(doc);
        if (doc.getPageCount() > 1) {
            doc.deletePage(write, 2);
            doc.deletePage(write, 1);
        }
    };
    image.exportGraphics(&listener);
    EXPECT_FALSE(image.getLastErrorMsg().empty()) << "the missing pages are not reported";
    EXPECT_TRUE(fs::exists(dir / "img-1.png"));
}

TEST_F(ExportWhileEditingTest, ImageExportIgnoresPagesBeyondTheDocument) {
    addPage(makePage());
    xoj::exporting::PngExportFormat format;
    const PageRangeVector range = {{0, 9}};
    ImageExport image(OutputSource::headless(doc), dir / "img.png", format, EXPORT_BACKGROUND_ALL, range);
    DummyProgressListener listener;
    image.exportGraphics(&listener);
    EXPECT_EQ(image.getLastErrorMsg(), "");
    EXPECT_TRUE(fs::exists(dir / "img-1.png"));
}

}  // namespace
