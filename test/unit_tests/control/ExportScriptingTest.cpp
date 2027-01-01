/*
 * Xournal++
 *
 * Characterization of export as the command line (ExportHelper) and the Lua API (app.export) see it.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <config-features.h>
#include <config-test.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtest/gtest.h>

#include "../pdf/PdfFromObjects.h"
#include "control/Control.h"
#include "control/ExportHelper.h"
#include "control/OutputSource.h"
#include "gui/GladeSearchpath.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "pdf/base/XojPdfPage.h"
#include "plugin/Plugin.h"
#include "util/raii/CairoWrappers.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {
constexpr double WIDTH = 200;
constexpr double HEIGHT = 260;

struct TempDir {
    fs::path dir;
    TempDir() {
        gchar* raw = g_dir_make_tmp("xpp-export-unit-XXXXXX", nullptr);
        EXPECT_NE(raw, nullptr);
        dir = fs::path(raw);
        g_free(raw);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    fs::path operator/(const char* name) const { return dir / name; }
    std::vector<std::string> files() const {
        std::vector<std::string> names;
        for (const auto& e: fs::directory_iterator(dir)) {
            names.push_back(e.path().filename().string());
        }
        std::sort(names.begin(), names.end());
        return names;
    }
};

using Names = std::vector<std::string>;

void addLayerTo(const PageRef& page, Layer* layer) { page->addLayer(xoj::test::writeTo(*page), layer); }

/// A thick horizontal line across the page at height y
void addLine(Layer* layer, double y) {
    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(10);
    stroke->setColor(Color(0x000000U));
    stroke->addPoint(Point(0, y));
    stroke->addPoint(Point(WIDTH, y));
    layer->addElement(xoj::test::writeTo(*layer), std::move(stroke));
}

struct Doc {
    DocumentHandler handler;
    Document doc{&handler};
    explicit Doc(size_t pages) {
        for (size_t i = 0; i < pages; ++i) {
            doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(WIDTH, HEIGHT));
        }
    }
};

struct Png {
    int width = 0;
    int height = 0;
    bool transparentAt(int x, int y) const { return alphaAt(x, y) == 0; }
    int alphaAt(int x, int y) const {
        const guchar* p = gdk_pixbuf_read_pixels(pix.get()) + y * gdk_pixbuf_get_rowstride(pix.get()) +
                          x * gdk_pixbuf_get_n_channels(pix.get());
        return gdk_pixbuf_get_has_alpha(pix.get()) ? p[3] : 255;
    }
    std::shared_ptr<GdkPixbuf> pix;

    explicit Png(const fs::path& path) {
        GError* error = nullptr;
        GdkPixbuf* raw = gdk_pixbuf_new_from_file(path.string().c_str(), &error);
        EXPECT_NE(raw, nullptr) << path << ": " << (error ? error->message : "");
        g_clear_error(&error);
        if (raw) {
            pix.reset(raw, g_object_unref);
            width = gdk_pixbuf_get_width(raw);
            height = gdk_pixbuf_get_height(raw);
        }
    }
};

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream content;
    content << in.rdbuf();
    return content.str();
}

size_t pdfPageCount(const fs::path& path) {
    Doc out(0);
    EXPECT_TRUE(out.doc.readPdf(path, true, false)) << path;
    return out.doc.getPageCount();
}

void image(Document* doc, const fs::path& out, const char* range = nullptr, const char* layers = nullptr, int dpi = -1,
           int width = -1, int height = -1, ExportBackgroundType bg = EXPORT_BACKGROUND_ALL) {
    ExportHelper::exportImg(OutputSource::headless(*doc), out, range, layers, dpi, width, height, bg);
}

void pdf(Document* doc, const fs::path& out, const char* range = nullptr, const char* layers = nullptr,
         bool progressive = false) {
    ExportHelper::exportPdf(OutputSource::headless(*doc), out, range, layers, EXPORT_BACKGROUND_ALL, progressive,
                            PdfExportBackend::DEFAULT);
}

template <class Function>
std::string messageOf(const Function& f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "<no exception>";
}

std::pair<int, int> pngSize(Document* doc, const TempDir& tmp, int dpi, int width, int height) {
    image(doc, tmp / "size.png", nullptr, nullptr, dpi, width, height);
    const Png png(tmp / "size.png");
    return {png.width, png.height};
}
}  // namespace

TEST(ExportScripting, PngSizeIsSetByDpiThenWidthThenHeight) {
    TempDir tmp;
    Doc d(1);
    EXPECT_EQ(pngSize(&d.doc, tmp, -1, -1, -1), std::make_pair(833, 1083)) << "300 dpi by default";
    EXPECT_EQ(pngSize(&d.doc, tmp, 144, -1, -1), std::make_pair(400, 520));
    EXPECT_EQ(pngSize(&d.doc, tmp, -1, 100, -1), std::make_pair(100, 130));
    EXPECT_EQ(pngSize(&d.doc, tmp, -1, -1, 520), std::make_pair(400, 520));
    EXPECT_EQ(pngSize(&d.doc, tmp, 144, 100, 260), std::make_pair(400, 520));
    EXPECT_EQ(pngSize(&d.doc, tmp, 0, 100, 260), std::make_pair(100, 130));
}

TEST(ExportScripting, ImagesOfSeveralPagesAreNumberedByPage) {
    Doc d(3);
    {
        TempDir tmp;
        image(&d.doc, tmp / "out.png", nullptr, nullptr, 72);
        EXPECT_EQ(tmp.files(), (Names{"out-1.png", "out-2.png", "out-3.png"}));
    }
    {
        TempDir tmp;
        image(&d.doc, tmp / "out.svg", "1,3");
        EXPECT_EQ(tmp.files(), (Names{"out-1.svg", "out-3.svg"}));
    }
    {
        TempDir tmp;
        image(&d.doc, tmp / "out.png", "2", nullptr, 72);
        EXPECT_EQ(tmp.files(), (Names{"out.png"}));
    }
    {
        TempDir tmp;
        image(&d.doc, tmp / "out.png", "2,2", nullptr, 72);
        EXPECT_EQ(tmp.files(), (Names{"out-2.png"})) << "two ranges count as several pages";
    }
    {
        TempDir tmp;
        Doc one(1);
        image(&one.doc, tmp / "out.svg");
        EXPECT_EQ(tmp.files(), (Names{"out.svg"}));
    }
}

/// ".svg" in any case gives SVG; whatever else is written as PNG under the name given
TEST(ExportScripting, ImageFormatIsGuessedFromTheExtension) {
    TempDir tmp;
    Doc d(1);
    image(&d.doc, tmp / "a.svg");
    image(&d.doc, tmp / "b.SVG", nullptr, nullptr, 72);
    image(&d.doc, tmp / "c.jpg", nullptr, nullptr, 72);
    image(&d.doc, tmp / "d", nullptr, nullptr, 72);

    const std::string svg = readFile(tmp / "a.svg");
    EXPECT_EQ(svg.rfind("<?xml", 0), 0U);
    EXPECT_NE(svg.find("width=\"200\" height=\"260\""), std::string::npos) << svg.substr(0, 300);
    EXPECT_EQ(readFile(tmp / "b.SVG").rfind("<?xml", 0), 0U);
    for (const char* name: {"c.jpg", "d"}) {
        EXPECT_EQ(readFile(tmp / name).substr(1, 3), "PNG") << name;
    }
}

TEST(ExportScripting, BackgroundAndLayerOptionsOfImages) {
    TempDir tmp;
    Doc d(1);
    auto page = d.doc.getPage(0);
    addLine(page->getSelectedLayer(), 50);
    auto* second = new Layer();
    addLayerTo(page, second);
    addLine(second, 150);

    image(&d.doc, tmp / "all.png", nullptr, nullptr, 72);
    image(&d.doc, tmp / "none.png", nullptr, nullptr, 72, -1, -1, EXPORT_BACKGROUND_NONE);
    image(&d.doc, tmp / "second.png", nullptr, "2", 72, -1, -1, EXPORT_BACKGROUND_NONE);

    EXPECT_EQ(Png(tmp / "all.png").alphaAt(5, 5), 255);
    EXPECT_TRUE(Png(tmp / "none.png").transparentAt(5, 5));
    EXPECT_EQ(Png(tmp / "none.png").alphaAt(100, 50), 255);
    EXPECT_TRUE(Png(tmp / "second.png").transparentAt(100, 50));
    EXPECT_EQ(Png(tmp / "second.png").alphaAt(100, 150), 255);
}

TEST(ExportScripting, ImageErrors) {
    TempDir tmp;
    Doc d(2);
    for (const char* name: {"no/such/dir.png", "no/such/dir.svg"}) {
        const std::string message = messageOf([&] { image(&d.doc, tmp / name); });
        EXPECT_EQ(message.rfind("The folder ", 0), 0U) << message;
    }
    EXPECT_EQ(messageOf([&] { image(&d.doc, tmp / "out.png", "3"); }),
              "ElementRange::parse(): given element index is larger than maximum count.");
    EXPECT_EQ(messageOf([&] { image(&d.doc, tmp / "out.png", nullptr, "x"); }),
              "ElementRange::parse(): invalid element range.");
    EXPECT_EQ(tmp.files(), Names{});
}

TEST(ExportScripting, PdfRangesLayersAndErrors) {
    TempDir tmp;
    Doc d(3);
    auto* second = new Layer();
    addLayerTo(d.doc.getPage(0), second);
    addLine(d.doc.getPage(0)->getSelectedLayer(), 50);
    addLine(second, 150);

    pdf(&d.doc, tmp / "all.pdf");
    pdf(&d.doc, tmp / "range.pdf", "2-");
    pdf(&d.doc, tmp / "steps.pdf", "1", nullptr, true);
    pdf(&d.doc, tmp / "named.png");

    EXPECT_EQ(pdfPageCount(tmp / "all.pdf"), 3U);
    EXPECT_EQ(pdfPageCount(tmp / "range.pdf"), 2U);
    EXPECT_EQ(pdfPageCount(tmp / "steps.pdf"), 2U);
    EXPECT_EQ(readFile(tmp / "named.png").rfind("%PDF", 0), 0U) << "a PDF whatever the name says";

    EXPECT_NE(messageOf([&] { pdf(&d.doc, tmp / "no/such/dir.pdf"); }), "<no exception>");
    EXPECT_EQ(messageOf([&] { pdf(&d.doc, tmp / "x.pdf", "9"); }),
              "ElementRange::parse(): given element index is larger than maximum count.");
}

TEST(ExportScripting, PdfRefusesToOverwriteTheLinkedBackground) {
    TempDir tmp;
    Doc source(2);
    pdf(&source.doc, tmp / "bg.pdf");
    const std::string before = readFile(tmp / "bg.pdf");

    Doc d(0);
    ASSERT_TRUE(d.doc.readPdf(tmp / "bg.pdf", true, false));
    EXPECT_EQ(messageOf([&] { pdf(&d.doc, tmp / "bg.pdf"); }),
              "Do not overwrite the background PDF! This will cause errors!");
    EXPECT_EQ(readFile(tmp / "bg.pdf"), before);

    // The same for the file of an attached PDF next to a .xoj
    fs::copy_file(tmp / "bg.pdf", tmp / "doc.xoj.bg.pdf");
    ASSERT_TRUE(d.doc.readPdf(tmp / "doc.xoj.bg.pdf", true, true));
    EXPECT_EQ(messageOf([&] { pdf(&d.doc, tmp / "doc.xoj.bg.pdf"); }),
              "Do not overwrite the background PDF! This will cause errors!");
    EXPECT_EQ(readFile(tmp / "doc.xoj.bg.pdf"), before);

    // The original of an embedded one is not needed any more, but it is the user's file, and here nobody can be asked
    ASSERT_TRUE(d.doc.readPdf(tmp / "bg.pdf", true, true));
    EXPECT_EQ(
            messageOf([&] { pdf(&d.doc, tmp / "bg.pdf"); }),
            "\"bg.pdf\" is the original PDF which you opened. It is not replaced without asking: choose another name.");
    EXPECT_EQ(readFile(tmp / "bg.pdf"), before);
}

#ifdef ENABLE_PLUGINS
namespace {
/// Runs app.export for the given option table and returns the Lua error, or "" if there is none
std::string luaExport(Control* control, const TempDir& tmp, const std::string& options) {
    const fs::path plugin = tmp.dir / "plugin";
    fs::create_directories(plugin);
    std::ofstream(plugin / "plugin.ini") << "[about]\nauthor=Test\nversion=1.0\ndescription=Export\n"
                                            "[default]\nenabled=true\n[plugin]\nmainfile=main.lua\n";
    std::ofstream(plugin / "main.lua") << "function run()\n"
                                          "  local ok, err = pcall(app.export, "
                                       << options << ")\n  local f = assert(io.open([["
                                       << (plugin / "error.txt").string()
                                       << "]], 'w'))\n  f:write(ok and '' or err)\n  f:close()\nend\n";
    Plugin p(control, "ExportTest", plugin);
    p.loadScript();
    EXPECT_TRUE(p.isValid());
    EXPECT_TRUE(p.call("run"));
    return readFile(plugin / "error.txt");
}

std::string quoted(const fs::path& path) { return "[[" + path.string() + "]]"; }
}  // namespace

TEST(ExportScripting, LuaExportAcceptsPdfSvgAndPngOnly) {
    TempDir tmp;
    TempDir out;
    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
    auto control = std::make_unique<Control>(nullptr, &paths);
    control->getDocument()->addPage(xoj::test::writeTo(*control->getDocument()),
                                    std::make_shared<XojPage>(WIDTH, HEIGHT));

    for (const char* name: {"a.pdf", "b.svg", "c.png", "f.PNG", "g.PDF", "j.SVG"}) {
        EXPECT_EQ(luaExport(control.get(), tmp, "{outputFile = " + quoted(out / name) + "}"), "") << name;
    }
    EXPECT_EQ(out.files(), (Names{"a.pdf", "b.svg", "c.png", "f.PNG", "g.PDF", "j.SVG"}));
    EXPECT_EQ(readFile(out / "f.PNG").substr(1, 3), "PNG");
    EXPECT_NE(readFile(out / "j.SVG").find("<svg"), std::string::npos);
    EXPECT_EQ(readFile(out / "g.PDF").substr(0, 4), "%PDF");

    // Nothing is written for these, so the script must not take them for done
    for (const char* name: {"d.xoj", "e.xopp", "h.jpg", "i"}) {
        EXPECT_NE(luaExport(control.get(), tmp, "{outputFile = " + quoted(out / name) + "}")
                          .find("Unsupported export format"),
                  std::string::npos)
                << name;
        EXPECT_FALSE(fs::exists(out / name)) << name;
    }

    EXPECT_EQ(luaExport(control.get(), tmp, "{}"), "Missing output file!");
    EXPECT_EQ(luaExport(control.get(), tmp, "{outputFile = " + quoted(out / "x.png") + ", range = '2'}"),
              "Error exporting document: ElementRange::parse(): given element index is larger than maximum count.");

    EXPECT_EQ(luaExport(control.get(), tmp,
                        "{outputFile = " + quoted(out / "w.png") + ", pngWidth = 100, background = 'none'}"),
              "");
    const Png png(out / "w.png");
    EXPECT_EQ(png.width, 100);
    EXPECT_TRUE(png.transparentAt(5, 5));
}
#endif

// A hidden Background layer: the checkerboard which stands for it in the editor is in no export

namespace {
/// A document over a PDF of one page, filled red, with a link of its own
void openRedPdf(Document& doc) {
    ASSERT_TRUE(doc.readPdf(
            {}, true, true,
            std::make_unique<std::string>(*xoj::test::pdfFromObjects({
                    "<< /Type /Catalog /Pages 2 0 R >>",
                    "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
                    "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 260] /Contents 4 0 R /Annots [5 0 R] >>",
                    xoj::test::pdfStream("1 0 0 rg 0 0 200 260 re f\n"),
                    "<< /Type /Annot /Subtype /Link /Rect [10 10 60 30] "
                    "/A << /S /URI /URI (https://hidden.example.org) >> >>",
            }))));
}

void hideBackground(Document& doc, size_t page) {
    const PageRef p = doc.getPage(page);
    p->setLayerVisible(xoj::test::writeTo(*p), 0, false);
}

/// A pixel of a page of a PDF, on white paper
uint32_t pdfPixel(const fs::path& path, size_t page, int x, int y) {
    Doc out(0);
    EXPECT_TRUE(out.doc.readPdf(path, true, false)) << path;
    const auto pdfPage = out.doc.getPdfPage(page);
    if (!pdfPage) {
        ADD_FAILURE() << "no page " << page << " in " << path;
        return 0;
    }
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 260), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    pdfPage->render(cr.get());
    cairo_surface_flush(surface.get());
    uint32_t pixel = 0;
    std::memcpy(&pixel,
                cairo_image_surface_get_data(surface.get()) + y * cairo_image_surface_get_stride(surface.get()) + x * 4,
                sizeof(pixel));
    return pixel;
}

size_t linkCount(const fs::path& path, size_t page) {
    Doc out(0);
    EXPECT_TRUE(out.doc.readPdf(path, true, false)) << path;
    return out.doc.getPdfPage(page)->getLinks().size();
}

constexpr uint32_t WHITE = 0xffffffffU;
constexpr uint32_t BLACK = 0xff000000U;

const std::vector<PdfExportBackend> BACKENDS = {PdfExportBackend::CAIRO,
#ifdef ENABLE_QPDF
                                                PdfExportBackend::QPDF
#endif
};
}  // namespace

TEST(ExportHiddenBackground, anImageWithoutBackgroundIsTransparentThere) {
    TempDir tmp;
    Doc d(1);
    hideBackground(d.doc, 0);
    image(&d.doc, tmp / "none.png", nullptr, nullptr, 72, -1, -1, EXPORT_BACKGROUND_NONE);
    const Png png(tmp / "none.png");
    // Two neighbouring squares of the checkerboard
    EXPECT_TRUE(png.transparentAt(2, 2));
    EXPECT_TRUE(png.transparentAt(10, 2));

    image(&d.doc, tmp / "none.svg", nullptr, nullptr, -1, -1, -1, EXPORT_BACKGROUND_NONE);
    const std::string svg = readFile(tmp / "none.svg");
    ASSERT_NE(svg.find("<svg"), std::string::npos);
    // The checkerboard is a repeated picture
    EXPECT_EQ(svg.find("<pattern"), std::string::npos);
    EXPECT_EQ(svg.find("<image"), std::string::npos);
}

TEST(ExportHiddenBackground, anImageWithBackgroundIsWhiteThere) {
    TempDir tmp;
    Doc d(1);
    d.doc.getPage(0)->setBackgroundColor(xoj::test::writeTo(*d.doc.getPage(0)), Color(0x00ff00U));
    hideBackground(d.doc, 0);
    for (const auto background: {EXPORT_BACKGROUND_ALL, EXPORT_BACKGROUND_UNRULED}) {
        image(&d.doc, tmp / "white.png", nullptr, nullptr, 72, -1, -1, background);
        const Png png(tmp / "white.png");
        for (int x: {2, 10}) {
            const guchar* p = gdk_pixbuf_read_pixels(png.pix.get()) + 2 * gdk_pixbuf_get_rowstride(png.pix.get()) +
                              x * gdk_pixbuf_get_n_channels(png.pix.get());
            EXPECT_EQ((std::vector<int>{p[0], p[1], p[2], png.alphaAt(x, 2)}), (std::vector<int>{255, 255, 255, 255}))
                    << x;
        }
    }
}

TEST(ExportHiddenBackground, aPdfShowsNothingOfThePdfPage) {
    for (const auto backend: BACKENDS) {
        SCOPED_TRACE(static_cast<int>(backend));
        TempDir tmp;
        Doc d(0);
        openRedPdf(d.doc);
        hideBackground(d.doc, 0);
        const auto out = tmp / "out.pdf";
        // Without and with something drawn on the page
        for (bool drawn: {false, true}) {
            if (drawn) {
                auto* layer = d.doc.getPage(0)->getLayers()[0];
                addLine(layer, 100);
            }
            ExportHelper::exportPdf(OutputSource::headless(d.doc), out, nullptr, nullptr, EXPORT_BACKGROUND_ALL, false,
                                    backend);
            EXPECT_EQ(pdfPixel(out, 0, 50, 50), WHITE) << drawn;
            EXPECT_EQ(pdfPixel(out, 0, 100, 100), drawn ? BLACK : WHITE);
            EXPECT_EQ(linkCount(out, 0), 0U) << "a link of the hidden PDF page";
            Doc read(0);
            ASSERT_TRUE(read.doc.readPdf(out, true, false));
            EXPECT_EQ(read.doc.getPage(0)->getWidth(), 200);
            EXPECT_EQ(read.doc.getPage(0)->getHeight(), 260);
        }
    }
}

TEST(ExportHiddenBackground, aPdfPageShownTwiceIsHiddenOnlyWhereItIsHidden) {
    for (const auto backend: BACKENDS) {
        SCOPED_TRACE(static_cast<int>(backend));
        for (size_t hidden: {0U, 1U}) {
            SCOPED_TRACE(hidden);
            TempDir tmp;
            Doc d(0);
            openRedPdf(d.doc);
            d.doc.insertPage(xoj::test::writeTo(d.doc), std::make_shared<XojPage>(*d.doc.getPage(0)), 1);
            hideBackground(d.doc, hidden);
            const auto out = tmp / "out.pdf";
            ExportHelper::exportPdf(OutputSource::headless(d.doc), out, nullptr, nullptr, EXPORT_BACKGROUND_ALL, false,
                                    backend);
            EXPECT_EQ(pdfPixel(out, hidden, 50, 50), WHITE);
            EXPECT_EQ(pdfPixel(out, 1 - hidden, 50, 50), 0xffff0000U);
        }
    }
}

TEST(ExportHiddenBackground, layerByLayerAndARangeOfLayersShowNothingThereEither) {
    TempDir tmp;
    Doc d(0);
    openRedPdf(d.doc);
    const PageRef page = d.doc.getPage(0);
    addLine(page->getLayers()[0], 100);
    auto* top = new Layer();
    addLine(top, 200);
    addLayerTo(page, top);
    hideBackground(d.doc, 0);
    const auto out = tmp / "out.pdf";
    for (const auto backend: BACKENDS) {
        pdf(&d.doc, out, nullptr, nullptr, true);
        ASSERT_EQ(pdfPageCount(out), 2U);
        EXPECT_EQ(pdfPixel(out, 0, 50, 50), WHITE);
        EXPECT_EQ(pdfPixel(out, 0, 100, 200), WHITE);
        EXPECT_EQ(pdfPixel(out, 1, 100, 200), BLACK);
        ExportHelper::exportPdf(OutputSource::headless(d.doc), out, nullptr, "2", EXPORT_BACKGROUND_ALL, false,
                                backend);
        EXPECT_EQ(pdfPixel(out, 0, 50, 50), WHITE);
        EXPECT_EQ(pdfPixel(out, 0, 100, 100), WHITE);
        EXPECT_EQ(pdfPixel(out, 0, 100, 200), BLACK);
    }
    image(&d.doc, tmp / "range.png", nullptr, "2", 72, -1, -1, EXPORT_BACKGROUND_NONE);
    const Png png(tmp / "range.png");
    EXPECT_TRUE(png.transparentAt(50, 50));
    EXPECT_TRUE(png.transparentAt(100, 100));
    EXPECT_FALSE(png.transparentAt(100, 200));
}
