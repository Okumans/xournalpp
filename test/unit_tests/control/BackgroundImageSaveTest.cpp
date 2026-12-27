/*
 * Xournal++
 *
 * Image backgrounds in saved files: shared by pages, cloned in old files, linked under names XML cannot hold
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <cairo-pdf.h>
#include <config-test.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtest/gtest.h>
#include <zip.h>

#include "control/xojfile/LegacyXoppExportHandler.h"
#include "model/BackgroundImage.h"
#include "model/DocumentHandler.h"
#include "model/PageType.h"
#include "model/XojPage.h"

#include "DocumentEdit.h"
#include "SaveTestUtils.h"

using xoj::test::loadWithoutErrors;
using xoj::test::save;
using xoj::test::TempDir;

namespace {

/// Writes an image with enough detail that it does not compress away
void writeImage(const fs::path& path, int width, int height, int seed = 1) {
    GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, false, 8, width, height);
    guchar* pixels = gdk_pixbuf_get_pixels(pixbuf);
    const int stride = gdk_pixbuf_get_rowstride(pixbuf);
    unsigned noise = static_cast<unsigned>(seed);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            noise = noise * 1103515245U + 12345U;
            guchar* p = pixels + y * stride + x * 3;
            p[0] = static_cast<guchar>((x * 255 / width) + ((noise >> 16) & 7));
            p[1] = static_cast<guchar>((y * 255 / height) + ((noise >> 19) & 7));
            p[2] = static_cast<guchar>(seed * 40 + ((noise >> 22) & 7));
        }
    }
    const std::string name(reinterpret_cast<const char*>(path.u8string().c_str()));
    ASSERT_TRUE(gdk_pixbuf_save(pixbuf, name.c_str(), "png", nullptr, nullptr));
    g_object_unref(pixbuf);
}

BackgroundImage loadImage(const fs::path& path, bool attach) {
    BackgroundImage image;
    GError* error = nullptr;
    image.loadFile(path, &error);
    if (error) {
        g_error_free(error);
    }
    image.setAttach(attach);
    return image;
}

void addPage(Document& doc, const BackgroundImage& image) {
    auto page = std::make_shared<XojPage>(300, 400);
    page->setBackgroundImage(xoj::test::writeTo(*page), image);
    page->setBackgroundType(xoj::test::writeTo(*page), PageType(PageTypeFormat::Image));
    doc.addPage(xoj::test::writeTo(doc), std::move(page));
}

/// A first page showing a PDF page: such a document is saved as a ZIP
void addPdfPage(Document& doc, const fs::path& pdf) {
    cairo_surface_t* surface =
            cairo_pdf_surface_create(reinterpret_cast<const char*>(pdf.u8string().c_str()), 300, 400);
    cairo_t* cr = cairo_create(surface);
    cairo_show_page(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    ASSERT_TRUE(doc.readPdf(pdf, false, true));
    auto page = std::make_shared<XojPage>(300, 400);
    page->setBackgroundPdfPageNr(xoj::test::writeTo(*page), 0);
    page->setBackgroundType(xoj::test::writeTo(*page), PageType(PageTypeFormat::Pdf));
    doc.addPage(xoj::test::writeTo(doc), std::move(page));
}

std::vector<std::string> attachmentsNextTo(const fs::path& notebook) {
    std::vector<std::string> names;
    const auto prefix = notebook.filename().string() + ".bg_";
    for (const auto& entry: fs::directory_iterator(notebook.parent_path())) {
        if (entry.path().filename().string().starts_with(prefix)) {
            names.push_back(entry.path().filename().string());
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::vector<std::string> imagesInZip(const fs::path& notebook) {
    std::vector<std::string> names;
    zip_t* zip = xoj::test::openZip(notebook);
    if (!zip) {
        ADD_FAILURE() << notebook << " is not a ZIP";
        return names;
    }
    for (zip_int64_t i = 0; i < zip_get_num_entries(zip, 0); ++i) {
        const std::string name = zip_get_name(zip, static_cast<zip_uint64_t>(i), 0);
        if (name.starts_with("attachments/bg_")) {
            names.push_back(name);
        }
    }
    zip_discard(zip);
    return names;
}

/// The different pixbufs of the image pages; fails if an image page has none
std::set<const GdkPixbuf*> pixbufs(Document& doc) {
    std::set<const GdkPixbuf*> res;
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        PageRef page = doc.getPage(i);
        if (page->getBackgroundType().isImagePage()) {
            const GdkPixbuf* pixbuf = page->getBackgroundImage().getPixbuf();
            EXPECT_NE(pixbuf, nullptr) << "page " << i << " lost its image";
            res.insert(pixbuf);
        }
    }
    return res;
}

int redOf(Document& doc, size_t page) {
    const GdkPixbuf* pixbuf = doc.getPage(page)->getBackgroundImage().getPixbuf();
    return pixbuf ? gdk_pixbuf_read_pixels(pixbuf)[2] : -1;
}

class BackgroundImageSave: public ::testing::Test {
protected:
    BackgroundImageSave(): dir("xopp_background_image_save"), doc(&handler) {}

    void SetUp() override {
        writeImage(dir.path / "a.png", 40, 30, 1);
        writeImage(dir.path / "b.png", 40, 30, 3);
    }

    TempDir dir;
    DocumentHandler handler;
    Document doc;
};

TEST_F(BackgroundImageSave, aClonedBackgroundOfAnOldFileShowsItsImage) {
    auto loaded = loadWithoutErrors(GET_TESTFILE(u8"load/clonedBackground.xopp"));
    ASSERT_EQ(loaded->getPageCount(), 4U);
    EXPECT_EQ(pixbufs(*loaded).size(), 1U);
}

TEST_F(BackgroundImageSave, aSharedImageIsWrittenOnceNextToAPlainFile) {
    const auto image = loadImage(dir.path / "a.png", true);
    const auto other = loadImage(dir.path / "b.png", true);
    addPage(doc, image);
    addPage(doc, other);
    addPage(doc, image);
    const fs::path target = dir.path / "note.xopp";
    for (int round = 0; round < 2; ++round) {
        save(doc, target);
        EXPECT_EQ(attachmentsNextTo(target).size(), 2U);
        auto loaded = loadWithoutErrors(target);
        ASSERT_EQ(loaded->getPageCount(), 3U);
        EXPECT_EQ(pixbufs(*loaded).size(), 2U);
        EXPECT_EQ(redOf(*loaded, 0), redOf(doc, 0));
        EXPECT_EQ(redOf(*loaded, 1), redOf(doc, 1));
        EXPECT_EQ(redOf(*loaded, 2), redOf(doc, 0));

        // The loaded document saves and loads the same way
        const fs::path again = dir.path / "again.xopp";
        save(*loaded, again);
        EXPECT_EQ(attachmentsNextTo(again).size(), 2U);
        EXPECT_EQ(pixbufs(*loadWithoutErrors(again)).size(), 2U);
    }
}

TEST_F(BackgroundImageSave, aSharedImageIsStoredOnceInAZip) {
    addPdfPage(doc, dir.path / "bg.pdf");
    const auto image = loadImage(dir.path / "a.png", true);
    addPage(doc, image);
    addPage(doc, loadImage(dir.path / "b.png", true));
    addPage(doc, image);
    const fs::path target = dir.path / "note.xopp";
    save(doc, target);
    EXPECT_EQ(imagesInZip(target).size(), 2U);
    auto loaded = loadWithoutErrors(target);
    ASSERT_EQ(loaded->getPageCount(), 4U);
    EXPECT_EQ(pixbufs(*loaded).size(), 2U);
    EXPECT_EQ(redOf(*loaded, 3), redOf(*loaded, 1));
    EXPECT_NE(redOf(*loaded, 2), redOf(*loaded, 1));

    const fs::path again = dir.path / "again.xopp";
    save(*loaded, again);
    EXPECT_EQ(imagesInZip(again).size(), 2U);
    EXPECT_EQ(pixbufs(*loadWithoutErrors(again)).size(), 2U);
}

TEST_F(BackgroundImageSave, aSharedLinkedImageIsLoadedOnce) {
    const auto image = loadImage(dir.path / "a.png", false);
    addPage(doc, image);
    addPage(doc, image);
    const fs::path target = dir.path / "note.xopp";
    save(doc, target);
    EXPECT_TRUE(attachmentsNextTo(target).empty());
    auto loaded = loadWithoutErrors(target);
    EXPECT_EQ(pixbufs(*loaded).size(), 1U);
    EXPECT_FALSE(loaded->getPage(1)->getBackgroundImage().isAttached());
}

TEST_F(BackgroundImageSave, deletingAPageBetweenSaves) {
    const auto image = loadImage(dir.path / "a.png", true);
    addPage(doc, image);
    addPage(doc, image);
    addPage(doc, image);
    const fs::path target = dir.path / "note.xopp";
    save(doc, target);
    doc.deletePage(xoj::test::writeTo(doc), 0);  // the one which named the attachment first
    save(doc, target);
    auto loaded = loadWithoutErrors(target);
    ASSERT_EQ(loaded->getPageCount(), 2U);
    EXPECT_EQ(pixbufs(*loaded).size(), 1U);
    EXPECT_EQ(attachmentsNextTo(target).size(), 1U);
}

TEST_F(BackgroundImageSave, anAutosaveDoesNotDisturbTheNextSave) {
    const auto image = loadImage(dir.path / "a.png", true);
    addPage(doc, image);
    addPage(doc, image);
    const fs::path target = dir.path / "note.xopp";
    const fs::path autosave = dir.path / "note.autosave.xopp";
    save(doc, target);

    // As AutosaveJob: the document is not told anything
    SaveHandler saver;
    saver.prepareSave(&doc, autosave);
    saver.saveTo(autosave);
    ASSERT_EQ(saver.getErrorMessage(), "");
    EXPECT_EQ(attachmentsNextTo(autosave).size(), 1U);
    EXPECT_EQ(pixbufs(*loadWithoutErrors(autosave)).size(), 1U);

    save(doc, target);
    EXPECT_EQ(attachmentsNextTo(target).size(), 1U);
    EXPECT_EQ(pixbufs(*loadWithoutErrors(target)).size(), 1U);
}

/// Names XML cannot hold: with a forbidden control character, or not valid UTF-8 (on Windows every name is Unicode)
std::vector<std::string> namesXmlCannotHold(const std::string& extension) {
    std::vector<std::string> names{"page\x01" + extension};
#ifndef _WIN32
    names.push_back("caf\xe9" + extension);
#endif
    return names;
}

#ifndef _WIN32  // where no file can have such a name
TEST_F(BackgroundImageSave, aLinkedImageWithANameXmlCannotHoldIsAttached) {
    for (const std::string& name: namesXmlCannotHold(".png")) {
        SCOPED_TRACE(name);
        const fs::path source = dir.path / fs::path(name);
        fs::copy_file(dir.path / "a.png", source, fs::copy_options::overwrite_existing);
        Document notebook(&handler);
        const auto image = loadImage(source, false);
        addPage(notebook, image);
        addPage(notebook, image);
        const fs::path target = dir.path / "note.xopp";
        save(notebook, target);
        save(notebook, target);  // It stays attached
        auto loaded = loadWithoutErrors(target);
        ASSERT_NE(loaded, nullptr);
        ASSERT_EQ(loaded->getPageCount(), 2U);
        EXPECT_EQ(pixbufs(*loaded).size(), 1U);
        EXPECT_TRUE(loaded->getPage(0)->getBackgroundImage().isAttached());
    }
}

TEST_F(BackgroundImageSave, aLinkedImageWithATabInItsNameStaysLinked) {
    const fs::path source = dir.path / "a\tb.png";
    fs::copy_file(dir.path / "a.png", source);
    addPage(doc, loadImage(source, false));
    const fs::path target = dir.path / "note.xopp";
    save(doc, target);
    auto loaded = loadWithoutErrors(target);
    ASSERT_EQ(loaded->getPageCount(), 1U);
    EXPECT_EQ(pixbufs(*loaded).size(), 1U);
}
#endif

/// There is nothing to attach, but the notebook must still open
TEST_F(BackgroundImageSave, aMissingImageWithANameXmlCannotHoldLeavesTheFileReadable) {
    for (const std::string& name: namesXmlCannotHold(".png")) {
        SCOPED_TRACE(name);
        Document notebook(&handler);
        addPage(notebook, loadImage(dir.path / name, false));
        const fs::path target = dir.path / "note.xopp";
        save(notebook, target);
        std::vector<std::string> errors;
        LoadHandler loader(&errors);
        std::unique_ptr<Document> loaded;
        ASSERT_NO_THROW(loaded = loader.loadDocument(target));
        ASSERT_NE(loaded, nullptr);
        EXPECT_EQ(loaded->getPageCount(), 1U);
        EXPECT_EQ(errors.size(), 1U) << "the missing image is reported";
    }
}

TEST_F(BackgroundImageSave, aMissingPdfWithANameXmlCannotHoldLeavesTheFileReadable) {
    for (const std::string& name: namesXmlCannotHold(".pdf")) {
        SCOPED_TRACE(name);
        Document notebook(&handler);
        notebook.setPdfAttributes(dir.path / name, false);
        auto page = std::make_shared<XojPage>(300, 400);
        page->setBackgroundPdfPageNr(xoj::test::writeTo(*page), 0);
        page->setBackgroundType(xoj::test::writeTo(*page), PageType(PageTypeFormat::Pdf));
        notebook.addPage(xoj::test::writeTo(notebook), std::move(page));
        const fs::path target = dir.path / "note.xopp";
        save(notebook, target);
        std::vector<std::string> errors;
        LoadHandler loader(&errors);
        std::unique_ptr<Document> loaded;
        ASSERT_NO_THROW(loaded = loader.loadDocument(target));
        ASSERT_NE(loaded, nullptr);
        EXPECT_EQ(loaded->getPageCount(), 1U);
    }
}

#ifndef _WIN32
/// The export for older versions names a linked PDF, unless XML cannot hold the name
TEST_F(BackgroundImageSave, anExportDoesNotLinkAPdfByANameXmlCannotHold) {
    const fs::path pdf = dir.path / "caf\xe9.pdf";
    addPdfPage(doc, dir.path / "bg.pdf");
    fs::copy_file(dir.path / "bg.pdf", pdf);
    ASSERT_TRUE(doc.readPdf(pdf, false, false));
    const fs::path target = dir.path / "export.xopp";
    LegacyXoppExportHandler saver;
    saver.prepareSave(&doc, target);
    saver.saveTo(target);
    ASSERT_EQ(saver.getErrorMessage(), "");
    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    std::unique_ptr<Document> loaded;
    ASSERT_NO_THROW(loaded = loader.loadDocument(target));
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(errors, std::vector<std::string>{});
    EXPECT_EQ(loaded->getPdfPageCount(), 1U);
}
#endif

TEST_F(BackgroundImageSave, twentyPagesWithOnePhoto) {
    writeImage(dir.path / "photo.png", 1600, 1200, 2);
    const auto photo = loadImage(dir.path / "photo.png", true);
    Document zipped(&handler);
    addPdfPage(zipped, dir.path / "bg.pdf");
    for (int i = 0; i < 20; ++i) {
        addPage(doc, photo);
        addPage(zipped, photo);
    }
    const fs::path plain = dir.path / "plain.xopp";
    const fs::path zip = dir.path / "zip.xopp";
    save(doc, plain);
    save(zipped, zip);
    uintmax_t plainSize = fs::file_size(plain);
    for (const auto& name: attachmentsNextTo(plain)) {
        plainSize += fs::file_size(dir.path / name);
    }
    const auto photoSize = fs::file_size(dir.path / "photo.png");
    std::cout << "photo " << photoSize << " B; plain .xopp with attachments " << plainSize << " B; ZIP "
              << fs::file_size(zip) << " B\n";
    EXPECT_LT(plainSize, 2 * photoSize);
    EXPECT_LT(fs::file_size(zip), 2 * photoSize);
    EXPECT_EQ(pixbufs(*loadWithoutErrors(plain)).size(), 1U);
    EXPECT_EQ(pixbufs(*loadWithoutErrors(zip)).size(), 1U);
}

}  // namespace
