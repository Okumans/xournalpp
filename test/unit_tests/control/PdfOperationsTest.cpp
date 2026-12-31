/*
 * Xournal++
 *
 * Unit tests for PdfDocumentEditor, ZIP .xopp save/load with prune-on-save, in-memory QPdfExport,
 * whole-page rotation, and moving pages and layers.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <cairo-pdf.h>
#include <cairo.h>
#include <config-test.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtest/gtest.h>
#include <zip.h>

#include "control/Control.h"
#include "control/OutputSource.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "control/xojfile/LegacyXoppExportHandler.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "gui/GladeSearchpath.h"
#include "model/BackgroundImage.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/PageType.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "pdf/base/PdfDocumentEditor.h"
#include "pdf/base/XojPdfDocument.h"
#include "pdf/base/XojPdfExport.h"
#include "pdf/base/XojPdfExportFactory.h"
#include "undo/TransformPagesUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "util/PathUtil.h"
#include "util/XojPreviewExtractor.h"

#include "DocumentEdit.h"
#include "config-features.h"
#include "filesystem.h"

namespace {

struct TempFileGuard {
    fs::path path;
    explicit TempFileGuard(fs::path p): path(std::move(p)) {
        std::error_code ec;
        fs::remove(path, ec);
    }
    ~TempFileGuard() {
        std::error_code ec;
        fs::remove(path, ec);
    }
};

/// Creates a multi-page PDF with distinct sizes and an asymmetric colored marker in the top-left corner of page 0.
void writeAsymmetricTestPdf(const fs::path& path, size_t pageCount = 3) {
    cairo_surface_t* surface =
            cairo_pdf_surface_create(reinterpret_cast<const char*>(path.u8string().c_str()), 200, 300);
    cairo_t* cr = cairo_create(surface);
    for (size_t i = 0; i < pageCount; ++i) {
        const double w = (i == 0) ? 200.0 : (i == 1 ? 240.0 : 180.0);
        const double h = (i == 0) ? 300.0 : (i == 1 ? 200.0 : 260.0);
        cairo_pdf_surface_set_size(surface, w, h);

        cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
        cairo_rectangle(cr, 0, 0, w, h);
        cairo_fill(cr);

        // Paint distinct corner marker in top-left quadrant:
        // page 0 = red, page 1 = green, page 2 = blue
        if (i == 0) {
            cairo_set_source_rgb(cr, 1.0, 0.0, 0.0);
        } else if (i == 1) {
            cairo_set_source_rgb(cr, 0.0, 1.0, 0.0);
        } else {
            cairo_set_source_rgb(cr, 0.0, 0.0, 1.0);
        }
        cairo_rectangle(cr, 10.0, 10.0, 40.0, 40.0);
        cairo_fill(cr);
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

[[maybe_unused]] std::tuple<int, int, int> samplePdfPixel(const XojPdfDocument& doc, size_t pageIdx, int px, int py) {
    auto page = doc.getPage(pageIdx);
    EXPECT_TRUE(page != nullptr);
    const int w = static_cast<int>(std::lround(page->getWidth()));
    const int h = static_cast<int>(std::lround(page->getHeight()));
    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(surf);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_paint(cr);
    page->render(cr);
    cairo_destroy(cr);
    cairo_surface_flush(surf);
    const int stride = cairo_image_surface_get_stride(surf);
    const unsigned char* data = cairo_image_surface_get_data(surf);
    const unsigned char* p = data + py * stride + px * 4;
    // Cairo ARGB32 little-endian is B, G, R, A
    auto out = std::make_tuple(static_cast<int>(p[2]), static_cast<int>(p[1]), static_cast<int>(p[0]));
    cairo_surface_destroy(surf);
    return out;
}

std::string readFileRaw(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

[[maybe_unused]] std::string readZipEntry(const fs::path& zipPath, const char* entryName) {
    int err = 0;
    zip_t* z = zip_open(reinterpret_cast<const char*>(zipPath.u8string().c_str()), ZIP_RDONLY, &err);
    EXPECT_NE(z, nullptr);
    if (!z) {
        return {};
    }
    zip_stat_t st{};
    if (zip_stat(z, entryName, 0, &st) != 0) {
        zip_close(z);
        return {};
    }
    zip_file_t* f = zip_fopen(z, entryName, 0);
    EXPECT_NE(f, nullptr);
    if (!f) {
        zip_close(z);
        return {};
    }
    std::string out(static_cast<size_t>(st.size), '\0');
    zip_fread(f, out.data(), out.size());
    zip_fclose(f);
    zip_close(z);
    return out;
}

}  // namespace

TEST(PdfOperations, BackgroundImageRotationIsClockwiseAndCopyOnWrite) {
    GdkPixbuf* raw = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, 20, 10);
    gdk_pixbuf_fill(raw, 0xFFFFFFFF);
    // Paint top-left 4x4 block pure red (R=255, G=0, B=0, A=255)
    guchar* pixels = gdk_pixbuf_get_pixels(raw);
    const int rowstride = gdk_pixbuf_get_rowstride(raw);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            guchar* p = pixels + y * rowstride + x * 4;
            p[0] = 255;
            p[1] = 0;
            p[2] = 0;
            p[3] = 255;
        }
    }

    TempFileGuard tmpPng(fs::temp_directory_path() / "xopp_test_rot_bg.png");
    ASSERT_TRUE(gdk_pixbuf_save(raw, reinterpret_cast<const char*>(tmpPng.path.u8string().c_str()), "png", nullptr,
                                nullptr));
    g_object_unref(raw);

    BackgroundImage bg;
    GError* err = nullptr;
    bg.loadFile(tmpPng.path, &err);
    ASSERT_EQ(err, nullptr);

    BackgroundImage rot90 = bg.rotated(90);
    EXPECT_TRUE(rot90.isAttached());
    // Original unchanged (20x10)
    EXPECT_EQ(gdk_pixbuf_get_width(bg.getPixbuf()), 20);
    EXPECT_EQ(gdk_pixbuf_get_height(bg.getPixbuf()), 10);
    // Rotated 90 CW -> 10x20, red pixel moved from top-left (1,1) to top-right (8,1)
    ASSERT_EQ(gdk_pixbuf_get_width(rot90.getPixbuf()), 10);
    ASSERT_EQ(gdk_pixbuf_get_height(rot90.getPixbuf()), 20);
    const guchar* rp = gdk_pixbuf_get_pixels(rot90.getPixbuf());
    const int rstride = gdk_pixbuf_get_rowstride(rot90.getPixbuf());
    const guchar* topRight = rp + 1 * rstride + 8 * 4;
    EXPECT_GT(topRight[0], 200);
    EXPECT_LT(topRight[1], 40);
    EXPECT_LT(topRight[2], 40);
}

#ifdef ENABLE_QPDF
namespace {
/// Page sizes of a PDF held in memory
std::vector<std::pair<long, long>> sizesOf(const xoj::pdf::PdfBytes& bytes) {
    XojPdfDocument doc;
    GError* err = nullptr;
    EXPECT_TRUE(doc.load(bytes, "", &err));
    std::vector<std::pair<long, long>> res;
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        res.emplace_back(std::lround(doc.getPage(i)->getWidth()), std::lround(doc.getPage(i)->getHeight()));
    }
    return res;
}
}  // namespace

TEST(PdfOperations, PdfDocumentEditorAppendRotatePrune) {
    constexpr auto turning = xoj::PageTransform::turning;
    using xoj::pdf::PdfDocumentEditor;
    using Sizes = std::vector<std::pair<long, long>>;
    TempFileGuard srcPdf(fs::temp_directory_path() / "xopp_test_editor_src.pdf");
    writeAsymmetricTestPdf(srcPdf.path, 3);

    // A subset, with a page twice, onto an empty PDF
    const auto appended = PdfDocumentEditor::appendPagesFromFile(nullptr, srcPdf.path, {2, 0, 0});
    ASSERT_TRUE(appended) << appended.errorMessage;
    EXPECT_EQ(appended.pages, (std::vector<size_t>{0, 1, 2}));
    EXPECT_EQ(sizesOf(appended.bytes), (Sizes{{180, 260}, {200, 300}, {200, 300}}));
    const auto again = PdfDocumentEditor::appendPagesFromFile(appended.bytes, srcPdf.path, {1});
    ASSERT_TRUE(again) << again.errorMessage;
    EXPECT_EQ(again.pages, (std::vector<size_t>{3}));

    // Page 1 turns as a copy, page 0 in place
    const auto rotated = PdfDocumentEditor::transformPages(
            appended.bytes, {{1, turning({200, 300}, 90), true}, {0, turning({180, 260}, -90), false}});
    ASSERT_TRUE(rotated) << rotated.errorMessage;
    EXPECT_EQ(rotated.pages, (std::vector<size_t>{3, 0}));
    EXPECT_EQ(sizesOf(rotated.bytes), (Sizes{{260, 180}, {200, 300}, {200, 300}, {300, 200}}));

    XojPdfDocument check;
    GError* err = nullptr;
    ASSERT_TRUE(check.load(rotated.bytes, "", &err));
    // The page copied from keeps its red marker at the top left, the copy has it at the top right
    auto [rOrig, gOrig, bOrig] = samplePdfPixel(check, 1, 25, 25);
    EXPECT_GT(rOrig, 200);
    EXPECT_LT(gOrig, 40);
    auto [rRot, gRot, bRot] = samplePdfPixel(check, 3, 275, 25);
    EXPECT_GT(rRot, 200);
    EXPECT_LT(gRot, 40);
    auto [rOldCorner, gOldCorner, bOldCorner] = samplePdfPixel(check, 3, 25, 25);
    EXPECT_GT(gOldCorner, 200);

    // Nothing to remove: the PDF itself
    EXPECT_EQ(PdfDocumentEditor::pruneToPages(rotated.bytes, {0, 1, 2, 3}).get(), rotated.bytes.get());

    const auto pruned = PdfDocumentEditor::pruneToPages(rotated.bytes, {0, 3});
    ASSERT_TRUE(pruned);
    EXPECT_EQ(sizesOf(pruned), (Sizes{{260, 180}, {300, 200}}));
}

TEST(PdfOperations, PdfDocumentEditorReportsErrors) {
    constexpr auto turning = xoj::PageTransform::turning;
    using xoj::pdf::PdfDocumentEditor;
    TempFileGuard srcPdf(fs::temp_directory_path() / "xopp_test_editor_errors.pdf");
    writeAsymmetricTestPdf(srcPdf.path, 2);
    const auto base = PdfDocumentEditor::appendPagesFromFile(nullptr, srcPdf.path, {0, 1}).bytes;
    ASSERT_TRUE(base);
    const auto garbage = std::make_shared<const std::string>("this is not a PDF");
    TempFileGuard garbageFile(fs::temp_directory_path() / "xopp_test_editor_garbage.pdf");
    std::ofstream(garbageFile.path, std::ios::binary) << *garbage;

    auto failed = [](const xoj::pdf::PdfEditResult& res) { return !res && !res.errorMessage.empty(); };
    EXPECT_TRUE(failed(PdfDocumentEditor::appendPagesFromFile(base, srcPdf.path, {2})));
    EXPECT_TRUE(failed(PdfDocumentEditor::appendPagesFromFile(base, garbageFile.path, {0})));
    EXPECT_TRUE(failed(PdfDocumentEditor::appendPagesFromFile(garbage, srcPdf.path, {0})));
    EXPECT_TRUE(failed(PdfDocumentEditor::transformPages(base, {{2, turning({200, 300}, 90), false}})));
    EXPECT_TRUE(failed(PdfDocumentEditor::transformPages(garbage, {{0, turning({200, 300}, 90), false}})));
    EXPECT_TRUE(failed(PdfDocumentEditor::transformPages(nullptr, {{0, turning({200, 300}, 90), false}})));

    std::string error;
    EXPECT_FALSE(PdfDocumentEditor::pruneToPages(base, {0, 2}, "", &error));
    EXPECT_FALSE(error.empty());
    error.clear();
    EXPECT_FALSE(PdfDocumentEditor::pruneToPages(garbage, {0}, "", &error));
    EXPECT_FALSE(error.empty());
}
#endif

#ifdef ENABLE_QPDF
TEST(PdfOperations, ZipSaveLoadPrunePreviewAndInMemoryQPdfExport) {
    TempFileGuard srcPdf(fs::temp_directory_path() / "xopp_test_zip_src.pdf");
    TempFileGuard outXopp(fs::temp_directory_path() / "xopp_test_zip_out.xopp");
    TempFileGuard outPlain(fs::temp_directory_path() / "xopp_test_plain_out.xopp");
    TempFileGuard outExportPdf(fs::temp_directory_path() / "xopp_test_inmem_export.pdf");
    writeAsymmetricTestPdf(srcPdf.path, 3);

    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(srcPdf.path, true, true));
    ASSERT_EQ(doc.getPageCount(), 3U);

    // Attach a simple preview surface so thumbnails/thumbnail.png is written
    cairo_surface_t* prevSurf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 32, 32);
    cairo_t* pcr = cairo_create(prevSurf);
    cairo_set_source_rgb(pcr, 0.2, 0.4, 0.8);
    cairo_paint(pcr);
    cairo_destroy(pcr);
    doc.setPreview(xoj::util::CairoSurfaceSPtr(prevSurf, xoj::util::adopt));

    // Delete page 1 (middle green page); live page 1 (old page 2) still has pdfPageNr == 2
    doc.deletePage(xoj::test::writeTo(doc), 1);
    ASSERT_EQ(doc.getPageCount(), 2U);
    EXPECT_EQ(doc.getPage(0)->getPdfPageNr(), 0U);
    EXPECT_EQ(doc.getPage(1)->getPdfPageNr(), 2U);

    SaveHandler saver;
    saver.prepareSave(&doc, outXopp.path);
    saver.saveTo(outXopp.path);
    ASSERT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();

    // Live indices MUST remain unmutated so Undo remains valid!
    EXPECT_EQ(doc.getPage(0)->getPdfPageNr(), 0U);
    EXPECT_EQ(doc.getPage(1)->getPdfPageNr(), 2U);

    // Verify clean mimetype and ZIP structure
    EXPECT_EQ(readZipEntry(outXopp.path, "mimetype"), "application/xournal++");
    EXPECT_FALSE(readZipEntry(outXopp.path, "attachments/bg.pdf").empty());
    EXPECT_FALSE(readZipEntry(outXopp.path, "thumbnails/thumbnail.png").empty());

    // Verify XojPreviewExtractor reads thumbnail.png from ZIP
    XojPreviewExtractor extractor;
    EXPECT_EQ(extractor.readFile(outXopp.path), PREVIEW_RESULT_IMAGE_READ);

    // Verify LoadHandler reads our clean ZIP back with pruned 2-page PDF
    auto reloaded = LoadHandler{}.loadDocument(outXopp.path);
    ASSERT_TRUE(reloaded != nullptr);
    ASSERT_EQ(reloaded->getPageCount(), 2U);
    EXPECT_EQ(reloaded->getPdfPageCount(), 2U);
    EXPECT_EQ(reloaded->getPage(0)->getPdfPageNr(), 0U);
    EXPECT_EQ(reloaded->getPage(1)->getPdfPageNr(), 1U);
    EXPECT_TRUE(reloaded->isAttachPdf());
    ASSERT_TRUE(reloaded->getPdfBytes() != nullptr);

    // Verify in-memory QPdfExport works even with no disk PDF path
    reloaded->setPdfAttributes("nonexistent-memory-only.pdf", true);
    auto pdfExport =
            XojPdfExportFactory::createExport(OutputSource::headless(*reloaded), nullptr, PdfExportBackend::QPDF);
    ASSERT_TRUE(pdfExport != nullptr);
    ASSERT_TRUE(pdfExport->createPdf(outExportPdf.path, false)) << pdfExport->getLastError();
    EXPECT_TRUE(fs::exists(outExportPdf.path));
    EXPECT_GT(fs::file_size(outExportPdf.path), 100U);

    // Verify 0-PDF-page fallback writes plain gzip (not ZIP)
    doc.deletePage(xoj::test::writeTo(doc), 1);
    doc.deletePage(xoj::test::writeTo(doc), 0);
    doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(200, 300));
    SaveHandler plainSaver;
    plainSaver.prepareSave(&doc, outPlain.path);
    plainSaver.saveTo(outPlain.path);
    ASSERT_TRUE(plainSaver.getErrorMessage().empty());
    const std::string raw = readFileRaw(outPlain.path);
    ASSERT_GE(raw.size(), 2U);
    EXPECT_EQ(static_cast<unsigned char>(raw[0]), 0x1F);
    EXPECT_EQ(static_cast<unsigned char>(raw[1]), 0x8B);
}
#endif


namespace {
/// A windowless Control over a fresh document
struct ControlFixture {
    GladeSearchpath paths;
    std::unique_ptr<Control> control;

    ControlFixture() {
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        control = std::make_unique<Control>(nullptr, &paths);
    }
    Document* doc() const { return control->getDocument(); }
    std::vector<XojPage*> pages() const {
        std::vector<XojPage*> res;
        for (size_t i = 0; i < doc()->getPageCount(); ++i) {
            res.push_back(doc()->getPage(i).get());
        }
        return res;
    }
};

BackgroundImage makeAttachedImage(int width, int height) {
    TempFileGuard png(fs::temp_directory_path() / "xopp_test_attached_bg_src.png");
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
}  // namespace

/// Saving goes through a temporary file: the image next to the notebook must carry the name of the notebook, not of the
/// temporary file.
TEST(PdfOperations, SavedNotebookFindsItsAttachedImageBackground) {
    const fs::path dir = fs::temp_directory_path() / "xopp_test_img_sidecar";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path target = dir / "notes.xopp";

    DocumentHandler handler;
    Document doc(&handler);
    auto page = std::make_shared<XojPage>(20.0, 10.0);
    page->setBackgroundImage(xoj::test::writeTo(*page), makeAttachedImage(20, 10));
    page->setBackgroundType(xoj::test::writeTo(*page), PageType{PageType::IMAGE});
    doc.addPage(xoj::test::writeTo(doc), page);

    fs::path temp = target;
    temp += ".tmp";
    SaveHandler saver;
    saver.prepareSave(&doc, target);
    saver.saveTo(temp);
    ASSERT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();
    fs::rename(temp, target);

    EXPECT_TRUE(fs::exists(target));
    EXPECT_TRUE(fs::exists(dir / "notes.xopp.bg_1.png"));
    for (const auto& entry: fs::directory_iterator(dir)) {
        EXPECT_EQ(entry.path().filename().string().find(".tmp"), std::string::npos) << entry.path();
    }
    auto reloaded = LoadHandler{}.loadDocument(target);
    ASSERT_TRUE(reloaded);
    EXPECT_NE(reloaded->getPage(0)->getBackgroundImage().getPixbuf(), nullptr);
    fs::remove_all(dir);
}

/// The other export formats have no container to embed the PDF in: it goes next to the exported file.
template <class Handler>
static void checkGzipExportKeepsEmbeddedPdf(const char* filename) {
    const fs::path dir = fs::temp_directory_path() / "xopp_test_gz_export";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path src = dir / "src.pdf";
    writeAsymmetricTestPdf(src, 3);

    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(src, true, true));
    doc.deletePage(xoj::test::writeTo(doc), 0);
    fs::remove(src);  // embedded: the original file is not needed any more

    const fs::path out = dir / filename;
    Handler saver;
    saver.prepareSave(&doc, out);
    saver.saveTo(out);
    ASSERT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();

    const std::string raw = readFileRaw(out);
    ASSERT_GE(raw.size(), 2U);
    EXPECT_EQ(static_cast<unsigned char>(raw[0]), 0x1F);
    EXPECT_EQ(static_cast<unsigned char>(raw[1]), 0x8B);

    auto reloaded = LoadHandler{}.loadDocument(out);
    ASSERT_TRUE(reloaded);
    ASSERT_EQ(reloaded->getPageCount(), 2U);
    for (size_t i = 0; i < 2; ++i) {
        auto pdfPage = reloaded->getPdfPage(reloaded->getPage(i)->getPdfPageNr());
        ASSERT_TRUE(pdfPage) << "page " << i;
        EXPECT_NEAR(pdfPage->getWidth(), i == 0 ? 240.0 : 180.0, 0.5);
    }
    fs::remove_all(dir);
}
TEST(PdfOperations, XojExportKeepsEmbeddedPdf) { checkGzipExportKeepsEmbeddedPdf<XojExportHandler>("out.xoj"); }
TEST(PdfOperations, LegacyXoppExportKeepsEmbeddedPdf) {
    checkGzipExportKeepsEmbeddedPdf<LegacyXoppExportHandler>("out.xopp");
}

TEST(PdfOperations, UnreadablePdfBytesLeaveTheDocumentUntouched) {
    TempFileGuard src(fs::temp_directory_path() / "xopp_test_replace_src.pdf");
    writeAsymmetricTestPdf(src.path, 3);
    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(src.path, true, true));
    const auto before = doc.getPdfBytes();

    EXPECT_FALSE(doc.replacePdfBytes(std::make_shared<const std::string>("this is not a PDF"), {}, true));
    EXPECT_EQ(doc.getPdfBytes(), before);
    EXPECT_EQ(doc.getPdfPageCount(), 3U);
    EXPECT_TRUE(doc.getPdfPage(1));
}

#ifdef ENABLE_QPDF
/// Pruning removes the pages, not the table of contents of the others
TEST(PdfOperations, PruningKeepsTheBookmarksOfTheRemainingPages) {
    TempFileGuard src(fs::temp_directory_path() / "xopp_test_outline_src.pdf");
    TempFileGuard out(fs::temp_directory_path() / "xopp_test_outline_out.xopp");
    {
        cairo_surface_t* surface = cairo_pdf_surface_create(src.path.string().c_str(), 200, 300);
        cairo_t* cr = cairo_create(surface);
        for (int i = 0; i < 3; ++i) {
            cairo_rectangle(cr, 10, 10, 20 + i, 20);
            cairo_fill(cr);
            const std::string name = "Chapter " + std::to_string(i + 1);
            const std::string link = "page=" + std::to_string(i + 1) + " pos=[0 0]";
            cairo_pdf_surface_add_outline(surface, CAIRO_PDF_OUTLINE_ROOT, name.c_str(), link.c_str(),
                                          CAIRO_PDF_OUTLINE_FLAG_OPEN);
            cairo_show_page(cr);
        }
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
    }
    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(src.path, true, true));
    ASSERT_EQ(doc.getContents().size(), 3U);

    doc.deletePage(xoj::test::writeTo(doc), 0);
    doc.movePage(xoj::test::writeTo(doc), 0, 1);  // chapter 3, chapter 2
    SaveHandler saver;
    saver.prepareSave(&doc, out.path);
    saver.saveTo(out.path);
    ASSERT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();

    int criticals = 0;
    const guint logHandler = g_log_set_handler(
            "Poppler", G_LOG_LEVEL_CRITICAL,
            +[](const char*, GLogLevelFlags, const char*, gpointer n) { ++*static_cast<int*>(n); }, &criticals);
    auto reloaded = LoadHandler{}.loadDocument(out.path);
    g_log_remove_handler("Poppler", logHandler);
    EXPECT_EQ(criticals, 0) << "the bookmark of the removed page leads nowhere";
    ASSERT_TRUE(reloaded);
    EXPECT_EQ(reloaded->getPdfPageCount(), 2U);
    std::map<std::string, std::string> labels;
    for (const auto& entry: reloaded->getContents()) {
        labels[entry.title] = entry.pageNumber;
    }
    EXPECT_EQ(labels["Chapter 3"], "1");
    EXPECT_EQ(labels["Chapter 2"], "2");
    EXPECT_EQ(labels["Chapter 1"], "");
}

TEST(PdfOperations, RotatingPagesTurnsBackgroundAndAnnotationsAndUndoes) {
    TempFileGuard src(fs::temp_directory_path() / "xopp_test_rotate_src.pdf");
    writeAsymmetricTestPdf(src.path, 3);
    ControlFixture f;
    ASSERT_TRUE(f.doc()->readPdf(src.path, true, true));
    // Pages 0 and 3 show the same PDF page
    f.doc()->addPage(xoj::test::writeTo(*f.doc()), std::make_shared<XojPage>(*f.doc()->getPage(0)));
    // And an image and a plain page
    auto imagePage = std::make_shared<XojPage>(20.0, 10.0);
    imagePage->setBackgroundImage(xoj::test::writeTo(*imagePage), makeAttachedImage(20, 10));
    imagePage->setBackgroundType(xoj::test::writeTo(*imagePage), PageType{PageType::IMAGE});
    f.doc()->addPage(xoj::test::writeTo(*f.doc()), imagePage);
    f.doc()->addPage(xoj::test::writeTo(*f.doc()), std::make_shared<XojPage>(100.0, 50.0));

    std::vector<const Stroke*> strokes;
    for (XojPage* p: f.pages()) {
        auto stroke = std::make_unique<Stroke>();
        stroke->addPoint(Point(2.0, 3.0));
        stroke->addPoint(Point(8.0, 9.0));
        strokes.push_back(stroke.get());
        p->getSelectedLayer()->addElement(xoj::test::writeTo(*p->getSelectedLayer()), std::move(stroke));
    }

    auto check = [&](size_t i, double w, double h, double x, double y, const char* step) {
        SCOPED_TRACE(std::string(step) + ", page " + std::to_string(i));
        auto page = f.doc()->getPage(i);
        EXPECT_NEAR(page->getWidth(), w, 0.5);
        EXPECT_NEAR(page->getHeight(), h, 0.5);
        EXPECT_NEAR(strokes[i]->getPoint(0).x, x, 1e-6);
        EXPECT_NEAR(strokes[i]->getPoint(0).y, y, 1e-6);
        if (page->getBackgroundType().isPdfPage()) {
            auto pdf = f.doc()->getPdfPage(page->getPdfPageNr());
            ASSERT_TRUE(pdf);
            EXPECT_NEAR(pdf->getWidth(), w, 0.5);
            EXPECT_NEAR(pdf->getHeight(), h, 0.5);
        }
        if (page->getBackgroundType().isImagePage()) {
            EXPECT_EQ(gdk_pixbuf_get_width(page->getBackgroundImage().getPixbuf()), static_cast<int>(w));
        }
    };
    auto checkOriginal = [&](const char* step) {
        check(0, 200, 300, 2, 3, step);
        check(1, 240, 200, 2, 3, step);
        check(2, 180, 260, 2, 3, step);
        check(3, 200, 300, 2, 3, step);
        check(4, 20, 10, 2, 3, step);
        check(5, 100, 50, 2, 3, step);
    };
    auto checkRotated = [&](const char* step) {
        check(0, 300, 200, 297, 2, step);
        check(1, 200, 240, 197, 2, step);
        check(2, 180, 260, 2, 3, step);
        check(3, 200, 300, 2, 3, step);  // the page sharing the PDF page does not turn along
        check(4, 10, 20, 7, 2, step);
        check(5, 50, 100, 47, 2, step);
        auto [r, g, b] = samplePdfPixel(f.doc()->getPdfDocument(), f.doc()->getPage(0)->getPdfPageNr(), 275, 25);
        EXPECT_GT(r, 200) << step;
        EXPECT_LT(g, 40) << step;
    };

    checkOriginal("start");
    f.control->getPageController().rotatePages({0, 1, 4, 5}, 90);
    checkRotated("rotated");
    auto* undo = f.control->getUndoRedoHandler();
    undo->undo();
    checkOriginal("undone");
    EXPECT_FALSE(undo->canUndo()) << "one gesture is one undo step";
    undo->redo();
    checkRotated("redone");
    undo->undo();
    checkOriginal("undone twice");

    // Both users of a shared PDF page at once
    f.control->getPageController().rotatePages({0, 3}, 180);
    check(0, 200, 300, 198, 297, "both turned");
    check(3, 200, 300, 198, 297, "both turned");
    undo->undo();
    checkOriginal("both undone");
    // Back and forth ends where it began
    for (int i = 0; i < 4; ++i) {
        f.control->getPageController().rotatePages({0}, 90);
    }
    check(0, 200, 300, 2, 3, "full turn");
}
#endif

TEST(PdfOperations, MovingPagesIsOneUndoStep) {
    ControlFixture f;
    for (int i = 0; i < 5; ++i) {
        f.doc()->addPage(xoj::test::writeTo(*f.doc()), std::make_shared<XojPage>(100.0 + i, 100.0));
    }
    const auto before = f.pages();
    f.control->getPageController().movePages({4, 0}, 3);
    const std::vector<XojPage*> moved{before[1], before[2], before[0], before[4], before[3]};
    EXPECT_EQ(f.pages(), moved);
    auto* undo = f.control->getUndoRedoHandler();
    undo->undo();
    EXPECT_EQ(f.pages(), before);
    EXPECT_FALSE(undo->canUndo());
    undo->redo();
    EXPECT_EQ(f.pages(), moved);
    // Dropping a block where it is adds nothing to the history
    undo->undo();
    f.control->getPageController().movePages({1, 2}, 2);
    EXPECT_EQ(f.pages(), before);
    EXPECT_FALSE(undo->canUndo());
}

TEST(PdfOperations, MovingLayersIsUndoable) {
    ControlFixture f;
    auto page = std::make_shared<XojPage>(100.0, 100.0);
    f.doc()->addPage(xoj::test::writeTo(*f.doc()), page);
    auto* lc = f.control->getLayerController();
    lc->pageSelected(0);
    lc->addNewLayer(false);
    lc->addNewLayer(false);
    ASSERT_EQ(page->getLayerCount(), 3U);
    auto layers = [&] { return std::vector<Layer*>(page->getLayers().begin(), page->getLayers().end()); };
    const auto before = layers();
    ASSERT_GE(before.size(), 3U);

    lc->moveLayerTo(1, 3);
    auto moved = before;
    std::rotate(moved.begin(), moved.begin() + 1, moved.begin() + 3);
    EXPECT_EQ(layers(), moved);
    f.control->getUndoRedoHandler()->undo();
    EXPECT_EQ(layers(), before);
    f.control->getUndoRedoHandler()->redo();
    EXPECT_EQ(layers(), moved);
    f.control->getUndoRedoHandler()->undo();
    EXPECT_EQ(layers(), before);

    // The background is not a layer to move, nor a place to move one to
    lc->moveLayerTo(0, 2);
    lc->moveLayerTo(2, 0);
    EXPECT_EQ(layers(), before);
}

/// A notebook that linked its PDF embeds it with the next save, and is then an embedding notebook
TEST(PdfOperations, SavingALinkedPdfEmbedsIt) {
    TempFileGuard src(fs::temp_directory_path() / "xopp_test_linked_src.pdf");
    TempFileGuard out(fs::temp_directory_path() / "xopp_test_linked_out.xopp");
    writeAsymmetricTestPdf(src.path, 2);
    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(src.path, true, false));
    SaveHandler saver;
    saver.prepareSave(&doc, out.path);
    saver.saveTo(out.path);
    ASSERT_TRUE(saver.getErrorMessage().empty());
    saver.updateDocumentInfo(&doc);
    EXPECT_TRUE(doc.isAttachPdf());

    fs::remove(src.path);
    auto reloaded = LoadHandler{}.loadDocument(out.path);
    ASSERT_TRUE(reloaded);
    EXPECT_EQ(reloaded->getPdfPageCount(), 2U);
}

#ifdef ENABLE_QPDF
namespace {
/// Saves as the save job does, and returns the reloaded document
std::unique_ptr<Document> saveAndReload(Document& doc, const fs::path& target) {
    SaveHandler saver;
    saver.prepareSave(&doc, target);
    saver.saveTo(target);
    EXPECT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();
    saver.updateDocumentInfo(&doc);
    return LoadHandler{}.loadDocument(target);
}

std::vector<long> pdfWidthsOfPages(const Document& doc) {
    std::vector<long> res;
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        const auto pdf = doc.getPdfPage(doc.getPage(i)->getPdfPageNr());
        res.push_back(pdf ? std::lround(pdf->getWidth()) : -1);
    }
    return res;
}
}  // namespace

TEST(PdfOperations, InsertingPdfPagesIsOneUndoStepAndUnusedPagesArePruned) {
    TempFileGuard own(fs::temp_directory_path() / "xopp_test_insert_own.pdf");
    TempFileGuard other(fs::temp_directory_path() / "xopp_test_insert_other.pdf");
    TempFileGuard out(fs::temp_directory_path() / "xopp_test_insert_out.xopp");
    writeAsymmetricTestPdf(own.path, 1);    // width 200
    writeAsymmetricTestPdf(other.path, 3);  // widths 200, 240, 180

    ControlFixture f;
    ASSERT_TRUE(f.doc()->readPdf(own.path, true, true));
    f.doc()->addPage(xoj::test::writeTo(*f.doc()), std::make_shared<XojPage>(100.0, 50.0));
    const auto before = f.pages();

    ASSERT_EQ(f.control->getPageController().insertPdfPages(other.path, {2, 1}, 1), "");
    ASSERT_EQ(f.doc()->getPageCount(), 4U);
    EXPECT_EQ(f.pages().front(), before[0]);
    EXPECT_EQ(f.pages().back(), before[1]);
    EXPECT_EQ(pdfWidthsOfPages(*f.doc())[1], 180);
    EXPECT_EQ(pdfWidthsOfPages(*f.doc())[2], 240);
    EXPECT_NEAR(f.doc()->getPage(1)->getHeight(), 260, 0.5);
    const auto inserted = f.pages();

    auto* undo = f.control->getUndoRedoHandler();
    undo->undo();
    EXPECT_EQ(f.pages(), before);
    EXPECT_FALSE(undo->canUndo()) << "one gesture is one undo step";
    undo->redo();
    EXPECT_EQ(f.pages(), inserted);
    undo->undo();
    EXPECT_EQ(f.pages(), before);

    auto reloaded = saveAndReload(*f.doc(), out.path);
    ASSERT_TRUE(reloaded);
    EXPECT_EQ(reloaded->getPageCount(), 2U);
    EXPECT_EQ(reloaded->getPdfPageCount(), 1U);
    // The live document keeps the pages for redo
    undo->redo();
    EXPECT_EQ(pdfWidthsOfPages(*f.doc())[1], 180);
}

TEST(PdfOperations, AnOutOfRangePdfPageNumberSurvivesSavingAndStaysOutOfRange) {
    TempFileGuard src(fs::temp_directory_path() / "xopp_test_range_src.pdf");
    TempFileGuard out(fs::temp_directory_path() / "xopp_test_range_out.xopp");
    writeAsymmetricTestPdf(src.path, 3);
    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(src.path, true, true));
    doc.getPage(1)->setBackgroundPdfPageNr(xoj::test::writeTo(*doc.getPage(1)), 7);
    doc.deletePage(xoj::test::writeTo(doc), 0);  // one PDF page is left in use: that of the last page

    auto reloaded = saveAndReload(doc, out.path);
    ASSERT_TRUE(reloaded);
    ASSERT_EQ(reloaded->getPageCount(), 2U);
    EXPECT_EQ(reloaded->getPdfPageCount(), 1U);
    EXPECT_GE(reloaded->getPage(0)->getPdfPageNr(), reloaded->getPdfPageCount());
    EXPECT_EQ(pdfWidthsOfPages(*reloaded), (std::vector<long>{-1, 180}));
    EXPECT_EQ(doc.getPage(0)->getPdfPageNr(), 7U);
}

TEST(PdfOperations, ASecondSaveOfTheSamePagesTakesThePrunedPdfFromTheCache) {
    TempFileGuard src(fs::temp_directory_path() / "xopp_test_cache_src.pdf");
    TempFileGuard out(fs::temp_directory_path() / "xopp_test_cache_out.xopp");
    writeAsymmetricTestPdf(src.path, 3);
    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(src.path, true, true));
    doc.deletePage(xoj::test::writeTo(doc), 1);

    ASSERT_TRUE(saveAndReload(doc, out.path));
    const auto cached = doc.getCachedPrunedPdf(doc.getPdfRevision(), {0, 2});
    ASSERT_TRUE(cached);
    EXPECT_EQ(readZipEntry(out.path, "attachments/bg.pdf"), *cached);

    // Recognisable in the output: pruning again would not produce it
    const auto marked = std::make_shared<const std::string>(*cached + "\n% from the cache\n");
    doc.storeCachedPrunedPdf(doc.getPdfRevision(), {0, 2}, marked);
    ASSERT_TRUE(saveAndReload(doc, out.path));
    EXPECT_EQ(readZipEntry(out.path, "attachments/bg.pdf"), *marked);

    // Other pages: not the cached one
    doc.deletePage(xoj::test::writeTo(doc), 0);
    ASSERT_TRUE(saveAndReload(doc, out.path));
    EXPECT_NE(readZipEntry(out.path, "attachments/bg.pdf"), *marked);
}
#endif

TEST(PdfOperations, InsertingPdfPagesIntoANotebookWithoutAPdfMakesOneAndIsOneUndoStep) {
    TempFileGuard other(fs::temp_directory_path() / "xopp_test_insert_first_other.pdf");
    TempFileGuard out(fs::temp_directory_path() / "xopp_test_insert_first_out.xopp");
    writeAsymmetricTestPdf(other.path, 2);  // widths 200, 240
    ControlFixture f;
    f.doc()->addPage(xoj::test::writeTo(*f.doc()), std::make_shared<XojPage>(100.0, 50.0));
    const auto before = f.pages();

    ASSERT_EQ(f.control->getPageController().insertPdfPages(other.path, {1}, 1), "");
    ASSERT_EQ(f.doc()->getPageCount(), 2U);
    EXPECT_EQ(f.doc()->getPdfPageCount(), 1U);
    EXPECT_EQ(pdfWidthsOfPages(*f.doc()), (std::vector<long>{-1, 240}));
    const auto inserted = f.pages();

    auto* undo = f.control->getUndoRedoHandler();
    undo->undo();
    EXPECT_EQ(f.pages(), before);
    EXPECT_FALSE(undo->canUndo()) << "one gesture is one undo step";
    EXPECT_EQ(f.doc()->getPdfPageCount(), 0U);
    undo->redo();
    EXPECT_EQ(f.pages(), inserted);
    auto reloaded = saveAndReload(*f.doc(), out.path);
    ASSERT_TRUE(reloaded);
    EXPECT_EQ(reloaded->getPageCount(), 2U);
    EXPECT_EQ(reloaded->getPdfPageCount(), 1U);
}

TEST(PdfOperations, InsertingPdfPagesIsRefusedWhileTheOwnPdfIsMissing) {
    TempFileGuard other(fs::temp_directory_path() / "xopp_test_insert_missing_other.pdf");
    writeAsymmetricTestPdf(other.path, 2);
    ControlFixture f;
    f.doc()->setPdfAttributes(fs::temp_directory_path() / "xopp_test_no_such_file.pdf", false);
    auto page = std::make_shared<XojPage>(200.0, 300.0);
    page->setBackgroundPdfPageNr(xoj::test::writeTo(*page), 0);
    f.doc()->addPage(xoj::test::writeTo(*f.doc()), page);
    const auto before = f.pages();

    EXPECT_NE(f.control->getPageController().insertPdfPages(other.path, {0}, 1), "");
    EXPECT_EQ(f.pages(), before);
    EXPECT_EQ(f.doc()->getPdfBytes(), nullptr);
    EXPECT_EQ(f.doc()->getPdfPageCount(), 0U);
    EXPECT_EQ(page->getPdfPageNr(), 0U);
    EXPECT_FALSE(f.control->getUndoRedoHandler()->canUndo());
}


TEST(PdfOperations, AnEmbeddedPdfIsKeptWholeWhenEveryPageNumberIsOutOfRange) {
    TempFileGuard src(fs::temp_directory_path() / "xopp_test_all_out_src.pdf");
    TempFileGuard out(fs::temp_directory_path() / "xopp_test_all_out.xopp");
    writeAsymmetricTestPdf(src.path, 3);
    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(src.path, true, true));
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        doc.getPage(i)->setBackgroundPdfPageNr(xoj::test::writeTo(*doc.getPage(i)), 7 + i);
    }

    SaveHandler saver;
    saver.prepareSave(&doc, out.path);
    fs::remove(src.path);
    saver.saveTo(out.path);
    ASSERT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();

    auto reloaded = LoadHandler{}.loadDocument(out.path);
    ASSERT_TRUE(reloaded);
    EXPECT_EQ(reloaded->getPdfPageCount(), 3U);
    EXPECT_EQ(reloaded->getPage(0)->getPdfPageNr(), 7U);
    EXPECT_EQ(reloaded->getPage(2)->getPdfPageNr(), 9U);
}


TEST(PdfOperations, SidecarsAreNamedAfterTheTargetOfTheSaveNotTheFileWrittenTo) {
    const fs::path dir = fs::temp_directory_path() / "xopp_test_sidecar_target";
    fs::remove_all(dir);
    fs::create_directories(dir);

    DocumentHandler handler;
    Document doc(&handler);
    auto page = std::make_shared<XojPage>(20.0, 10.0);
    page->setBackgroundImage(xoj::test::writeTo(*page), makeAttachedImage(20, 10));
    page->setBackgroundType(xoj::test::writeTo(*page), PageType{PageType::IMAGE});
    doc.addPage(xoj::test::writeTo(doc), page);

    SaveHandler saver;
    saver.prepareSave(&doc, dir / "notes.xopp");
    saver.saveTo(dir / "scratch");
    ASSERT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();
    EXPECT_TRUE(fs::exists(dir / "notes.xopp.bg_1.png"));
    EXPECT_FALSE(fs::exists(dir / "scratch.bg_1.png"));
    fs::remove_all(dir);
}


#ifndef ENABLE_QPDF
/// Without QPDF no page can be left out, so the page numbers stay as they are
TEST(PdfOperations, WithoutQPdfSavingKeepsTheWholePdf) {
    TempFileGuard src(fs::temp_directory_path() / "xopp_test_noqpdf_save_src.pdf");
    TempFileGuard out(fs::temp_directory_path() / "xopp_test_noqpdf_save.xopp");
    writeAsymmetricTestPdf(src.path, 3);
    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(src.path, true, true));
    doc.deletePage(1);

    SaveHandler saver;
    saver.prepareSave(&doc, out.path);
    saver.saveTo(out.path);
    ASSERT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();

    auto reloaded = LoadHandler{}.loadDocument(out.path);
    ASSERT_TRUE(reloaded);
    EXPECT_EQ(reloaded->getPdfPageCount(), 3U);
    ASSERT_EQ(reloaded->getPageCount(), 2U);
    EXPECT_EQ(reloaded->getPage(0)->getPdfPageNr(), 0U);
    EXPECT_EQ(reloaded->getPage(1)->getPdfPageNr(), 2U);
}

TEST(PdfOperations, WithoutQPdfInsertingPdfPagesSaysWhyAndChangesNothing) {
    TempFileGuard other(fs::temp_directory_path() / "xopp_test_noqpdf_insert.pdf");
    writeAsymmetricTestPdf(other.path, 2);
    ControlFixture f;
    f.doc()->addPage(std::make_shared<XojPage>(200.0, 300.0));
    const auto before = f.pages();

    EXPECT_NE(f.control->getPageController().insertPdfPages(other.path, {0}, 1).find("QPDF"), std::string::npos);
    EXPECT_EQ(f.pages(), before);
    EXPECT_EQ(f.doc()->getPdfPageCount(), 0U);
    EXPECT_FALSE(f.control->getUndoRedoHandler()->canUndo());
}

TEST(PdfOperations, WithoutQPdfRotatingAPdfPageSaysWhyAndChangesNothing) {
    TempFileGuard src(fs::temp_directory_path() / "xopp_test_noqpdf_rotate.pdf");
    writeAsymmetricTestPdf(src.path, 1);
    ControlFixture f;
    ASSERT_TRUE(f.doc()->readPdf(src.path, true, true));
    f.doc()->addPage(std::make_shared<XojPage>(100.0, 50.0));
    const auto bytes = f.doc()->getPdfBytes();

    // A selection with a PDF page in it is refused as a whole
    xoj::PageChange quarterTurn;
    quarterTurn.degreesCW = 90;
    TransformPagesUndoAction action({f.doc()->getPage(0), f.doc()->getPage(1)}, quarterTurn);
    EXPECT_FALSE(action.redo(f.control.get()));
    EXPECT_NE(action.getErrorMessage().find("QPDF"), std::string::npos);
    EXPECT_EQ(f.doc()->getPdfBytes(), bytes);
    EXPECT_DOUBLE_EQ(f.doc()->getPage(0)->getWidth(), 200.0);
    EXPECT_DOUBLE_EQ(f.doc()->getPage(1)->getWidth(), 100.0);
}
#endif

namespace {

/// The audio links of a page: file and timestamp per element, in layer order
std::vector<std::pair<std::string, size_t>> audioLinks(const Document& doc) {
    std::vector<std::pair<std::string, size_t>> res;
    for (const Layer* l: doc.getPage(0)->getLayersView()) {
        for (const Element* e: l->getElementsView()) {
            if (const auto* audio = dynamic_cast<const AudioContent*>(e)) {
                res.emplace_back(audio->getAudioFilename().generic_string(), audio->getTimestamp());
            }
        }
    }
    return res;
}

void addStrokeTextAndShapeWithAudio(Document& doc) {
    auto* layer = doc.getPage(0)->getSelectedLayer();
    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(1.0);
    stroke->addPoint({10, 10});
    stroke->addPoint({20, 20});
    stroke->setAudioFilename("stroke.ogg");
    stroke->setTimestamp(1000);
    layer->addElement(xoj::test::writeTo(*layer), std::move(stroke));

    auto text = std::make_unique<Text>();
    text->setText("audio");
    text->setAudioFilename("text.ogg");
    text->setTimestamp(2000);
    layer->addElement(xoj::test::writeTo(*layer), std::move(text));

    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{50, 50}, 40, 30, 0}, Color(0xff0000U), ShapeStyle{});
    shape->setAudioFilename("shape.ogg");
    shape->setTimestamp(3000);
    layer->addElement(xoj::test::writeTo(*layer), std::move(shape));
}

std::unique_ptr<Document> loadWithoutErrors(const fs::path& path) {
    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    auto doc = loader.loadDocument(path);
    EXPECT_EQ(errors, std::vector<std::string>{});
    return doc;
}

void save(Document& doc, const fs::path& target) {
    SaveHandler saver;
    saver.prepareSave(&doc, target);
    saver.saveTo(target);
    ASSERT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();
    saver.updateDocumentInfo(&doc);
    doc.setFilepath(target);
}

/// Copies a ZIP notebook without one of its entries
void removeZipEntry(const fs::path& zipPath, const char* entry) {
    int err = 0;
    zip_t* z = zip_open(reinterpret_cast<const char*>(zipPath.u8string().c_str()), 0, &err);
    ASSERT_NE(z, nullptr);
    const auto index = zip_name_locate(z, entry, 0);
    ASSERT_GE(index, 0);
    ASSERT_EQ(zip_delete(z, static_cast<zip_uint64_t>(index)), 0);
    ASSERT_EQ(zip_close(z), 0);
}

struct TempDir {
    fs::path path;
    explicit TempDir(const char* name): path(fs::temp_directory_path() / name) {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

/// lecture.pdf, opened for annotation and saved as lecture.xopp
struct SavedLecture {
    TempDir dir;
    fs::path pdf = dir.path / "lecture.pdf";
    fs::path xopp = dir.path / "lecture.xopp";
    explicit SavedLecture(const char* name, size_t pages = 2): dir(name) {
        writeAsymmetricTestPdf(pdf, pages);
        DocumentHandler handler;
        Document doc(&handler);
        EXPECT_TRUE(doc.readPdf(pdf, true, false));
        save(doc, xopp);
    }
};

}  // namespace

TEST(PdfOperations, AudioLinksSurviveSavingAPdfNotebookTwice) {
    SavedLecture lecture("xopp_test_audio_links");
    auto doc = loadWithoutErrors(lecture.xopp);
    addStrokeTextAndShapeWithAudio(*doc);
    const auto links = audioLinks(*doc);
    ASSERT_EQ(links.size(), 3U);

    for (int round = 0; round < 2; ++round) {
        save(*doc, lecture.xopp);
        doc = loadWithoutErrors(lecture.xopp);
        ASSERT_TRUE(doc);
        EXPECT_EQ(audioLinks(*doc), links) << "round " << round;
    }
}

TEST(PdfOperations, AudioAttachmentsStayLinkedInAPdfNotebook) {
    TempDir dir("xopp_test_audio_attachment");
    writeAsymmetricTestPdf(dir.path / "bg.pdf", 1);
    DocumentHandler handler;
    auto doc = std::make_unique<Document>(&handler);  // the loader's own handler dies with it
    *doc = *loadWithoutErrors(GET_TESTFILE(u8"packaged_xopp/audioAttachment/new.xopp"));
    ASSERT_TRUE(doc->readPdf(dir.path / "bg.pdf", false, true));
    doc->getPage(0)->setBackgroundPdfPageNr(xoj::test::writeTo(*doc->getPage(0)), 0);
    const auto links = audioLinks(*doc);
    ASSERT_EQ(links.size(), 1U);
    EXPECT_EQ(links[0].first, "attachments/test.ogg") << "the attachment, not a temporary file";

    save(*doc, dir.path / "out.xopp");
    auto reloaded = loadWithoutErrors(dir.path / "out.xopp");
    EXPECT_EQ(audioLinks(*reloaded), links);
}

TEST(PdfOperations, AMissingAudioAttachmentIsReportedAndKeepsTheLink) {
    TempDir dir("xopp_test_audio_missing");
    const fs::path file = dir.path / "missing.xopp";
    fs::copy_file(GET_TESTFILE(u8"packaged_xopp/audioAttachment/new.xopp"), file);
    removeZipEntry(file, "attachments/test.ogg");

    std::vector<std::string> errors;
    auto doc = LoadHandler(&errors).loadDocument(file);
    ASSERT_TRUE(doc);
    EXPECT_FALSE(errors.empty());
    const auto links = audioLinks(*doc);
    ASSERT_EQ(links.size(), 1U);
    EXPECT_EQ(links[0].first, "attachments/test.ogg");
}

TEST(PdfOperations, AnEmbeddedPdfGivesNoNameOfItsOwn) {
    SavedLecture lecture("xopp_test_embedded_names");
    auto doc = loadWithoutErrors(lecture.xopp);
    EXPECT_TRUE(doc->hasPdf());
    EXPECT_EQ(doc->getPdfFilepath(), fs::path{});
    EXPECT_EQ(doc->createSaveFilename(Document::PDF, u8"default", u8"%{name}_annotated"), "lecture_annotated");
    EXPECT_EQ(doc->createSaveFilename(Document::XOPP, u8"default"), "lecture");
    doc->setFilepath("");  // as after loading with errors
    EXPECT_EQ(doc->createSaveFilename(Document::XOPP, u8"default"), "default");
}

TEST(PdfOperations, APdfEmbeddedBySavingNamesLikeAfterReopening) {
    SavedLecture lecture("xopp_test_saved_names");
    DocumentHandler handler;
    Document doc(&handler);
    ASSERT_TRUE(doc.readPdf(lecture.pdf, true, false));
    EXPECT_EQ(doc.createSaveFilename(Document::PDF, u8"default", u8"%{name}_annotated"), "lecture_annotated");
    save(doc, lecture.dir.path / "notes.xopp");
    EXPECT_EQ(doc.createSaveFilename(Document::PDF, u8"default", u8"%{name}_annotated"), "notes_annotated");
}

TEST(PdfOperations, AReopenedNotebookStillExportsItsBackground) {
    SavedLecture lecture("xopp_test_export_reopened", 1);
    auto doc = loadWithoutErrors(lecture.xopp);
    const fs::path out = lecture.dir.path / "out.pdf";
    auto exporter = XojPdfExportFactory::createExport(OutputSource::headless(*doc), nullptr, PdfExportBackend::DEFAULT);
    ASSERT_TRUE(exporter->createPdf(out, false)) << exporter->getLastError();

    XojPdfDocument pdf;
    GError* error = nullptr;
    ASSERT_TRUE(pdf.load(out, "", &error));
    const auto [r, g, b] = samplePdfPixel(pdf, 0, 30, 30);
    EXPECT_GT(r, 200);
    EXPECT_LT(g, 50);
    EXPECT_LT(b, 50);
}

#ifdef ENABLE_QPDF
TEST(PdfOperations, RotatingAndInsertingKeepAnEmbeddedPdfWithoutAPath) {
    SavedLecture lecture("xopp_test_embedded_edits");
    ControlFixture f;
    auto loaded = loadWithoutErrors(lecture.xopp);
    *f.doc() = *loaded;

    f.control->getPageController().rotatePages({0}, 90);
    ASSERT_TRUE(f.control->getUndoRedoHandler()->canUndo());
    EXPECT_EQ(f.doc()->getPdfFilepath(), fs::path{});
    ASSERT_EQ(f.control->getPageController().insertPdfPages(lecture.pdf, {0}, 1), "");
    EXPECT_EQ(f.doc()->getPdfFilepath(), fs::path{});
}

TEST(PdfOperations, PdfPagesInsertedIntoANotebookDoNotNameIt) {
    TempDir dir("xopp_test_insert_names");
    writeAsymmetricTestPdf(dir.path / "slides.pdf", 1);
    ControlFixture f;
    f.doc()->addPage(xoj::test::writeTo(*f.doc()), std::make_shared<XojPage>(200.0, 300.0));
    ASSERT_EQ(f.control->getPageController().insertPdfPages(dir.path / "slides.pdf", {0}, 1), "");
    EXPECT_EQ(f.doc()->getPdfFilepath(), fs::path{});
}
#endif

TEST(PdfOperations, AMissingEmbeddedPdfStaysReportedAcrossSaves) {
    SavedLecture lecture("xopp_test_embedded_missing");
    removeZipEntry(lecture.xopp, "attachments/bg.pdf");

    for (int round = 0; round < 2; ++round) {
        std::vector<std::string> errors;
        LoadHandler loader(&errors);
        auto doc = loader.loadDocument(lecture.xopp);
        ASSERT_TRUE(doc);
        EXPECT_TRUE(loader.isAttachedPdfMissing()) << "round " << round;
        EXPECT_EQ(loader.getMissingPdfFilename(), fs::path{}) << "round " << round;
        if (round == 0) {
            EXPECT_EQ(doc->getPdfFilepath(), fs::path{});
            EXPECT_FALSE(doc->hasPdf());
        }
        ASSERT_EQ(doc->getPageCount(), 2U);
        EXPECT_EQ(doc->getPage(1)->getPdfPageNr(), 1U);
        save(*doc, lecture.xopp);
    }
}

TEST(PdfOperations, AppendingNewPdfPagesStartsAfterTheHighestOneInUse) {
    TempDir dir("xopp_test_append_new");
    writeAsymmetricTestPdf(dir.path / "own.pdf", 3);
    ControlFixture f;
    ASSERT_TRUE(f.doc()->readPdf(dir.path / "own.pdf", true, true));
    // Page 0 of the PDF comes last, and one page is out of the PDF's range
    f.doc()->movePage(xoj::test::writeTo(*f.doc()), 0, 2);
    f.doc()->deletePage(xoj::test::writeTo(*f.doc()), 1);  // PDF page 2: the only one not in use
    auto beyond = std::make_shared<XojPage>(200.0, 300.0);
    beyond->setBackgroundPdfPageNr(xoj::test::writeTo(*beyond), 9);
    f.doc()->addPage(xoj::test::writeTo(*f.doc()), beyond);
    ASSERT_EQ(f.doc()->getPageCount(), 3U);

    f.control->getPageController().appendNewPdfPages();
    ASSERT_EQ(f.doc()->getPageCount(), 4U);
    EXPECT_EQ(f.doc()->getPage(3)->getPdfPageNr(), 2U);
}

namespace {
std::string readOrEmpty(const fs::path& p) { return fs::is_regular_file(p) ? readFileRaw(p) : std::string(); }

struct Replacement {
    TempDir dir{"xopp_test_replace_file"};
    fs::path target = dir.path / "doc.xopp";
    fs::path fresh = dir.path / "doc.xopp.tmp";
    fs::path backup = dir.path / "doc.xopp~";
    Replacement() {
        std::ofstream(target) << "old";
        std::ofstream(fresh) << "new";
    }
};
}  // namespace

TEST(PdfOperations, ReplacingAFileRemovesTheBackupOnlyOnceTheNewOneIsInPlace) {
    Replacement r;
    EXPECT_EQ(Util::replaceFile(r.fresh, r.target, r.backup), "");
    EXPECT_EQ(readOrEmpty(r.target), "new");
    EXPECT_FALSE(fs::exists(r.fresh));
    EXPECT_FALSE(fs::exists(r.backup));

    // The first save: there is nothing to back up
    fs::remove(r.target);
    std::ofstream(r.fresh) << "first";
    EXPECT_EQ(Util::replaceFile(r.fresh, r.target, r.backup), "");
    EXPECT_EQ(readOrEmpty(r.target), "first");
}

TEST(PdfOperations, ReplacingAFileThatFailsKeepsThePreviousOne) {
    Replacement r;
    auto failing = [&](const fs::path& from, const fs::path& to) {
        return from != r.fresh && Util::safeRenameFile(from, to);
    };
    EXPECT_NE(Util::replaceFile(r.fresh, r.target, r.backup, failing), "");
    EXPECT_EQ(readOrEmpty(r.target), "old");
    EXPECT_FALSE(fs::exists(r.fresh));
    EXPECT_FALSE(fs::exists(r.backup));

    std::ofstream(r.fresh) << "new";
    fs::create_directories(r.backup / "in the way");
    EXPECT_NE(Util::replaceFile(r.fresh, r.target, r.backup), "");
    EXPECT_EQ(readOrEmpty(r.target), "old");
}
