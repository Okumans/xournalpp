/*
 * Xournal++
 *
 * Where documents are written: never over the background PDF, never destroying the only copy, and without leaving
 * attachments behind
 *
 * @license GNU GPLv2 or later
 */

#include <csignal>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include <cairo-pdf.h>
#include <config-test.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtest/gtest.h>
#ifndef _WIN32
#include <sys/resource.h>
#endif

#include "control/CrashHandler.h"
#include "control/ExportHelper.h"
#include "control/OutputSource.h"
#include "control/xojfile/LegacyXoppExportHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/BackgroundImage.h"
#include "model/DocumentHandler.h"
#include "model/PageType.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"

#include "DocumentEdit.h"
#include "SaveTestUtils.h"

using xoj::test::loadWithoutErrors;
using xoj::test::save;
using xoj::test::TempDir;

namespace {

std::string bytesOf(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void writePdf(const fs::path& path) {
    cairo_surface_t* surface =
            cairo_pdf_surface_create(reinterpret_cast<const char*>(path.u8string().c_str()), 200, 200);
    cairo_t* cr = cairo_create(surface);
    cairo_show_page(cr);
    cairo_show_page(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

void writeImage(const fs::path& path) {
    GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, false, 8, 40, 40);
    gdk_pixbuf_fill(pixbuf, 0x336699ff);
    const std::string name(reinterpret_cast<const char*>(path.u8string().c_str()));
    ASSERT_TRUE(gdk_pixbuf_save(pixbuf, name.c_str(), "png", nullptr, nullptr));
    g_object_unref(pixbuf);
}

BackgroundImage attachedImage(const fs::path& path) {
    BackgroundImage image;
    GError* error = nullptr;
    image.loadFile(path, &error);
    EXPECT_EQ(error, nullptr);
    image.setAttach(true);
    return image;
}

void addImagePage(Document& doc, const BackgroundImage& image) {
    auto page = std::make_shared<XojPage>(300, 400);
    page->setBackgroundImage(xoj::test::writeTo(*page), image);
    page->setBackgroundType(xoj::test::writeTo(*page), PageType(PageTypeFormat::Image));
    doc.addPage(xoj::test::writeTo(doc), std::move(page));
}

void removeImage(Document& doc, size_t page) {
    doc.getPage(page)->setBackgroundType(xoj::test::writeTo(*doc.getPage(page)), PageType(PageTypeFormat::Plain));
}

/// A document whose pages are those of a PDF which it links to
void linkPdf(Document& doc, const fs::path& pdf) {
    writePdf(pdf);
    ASSERT_TRUE(doc.readPdf(pdf, true, false));
}

struct SaveTargets: public ::testing::Test {
    TempDir dir{"xopp_save_targets"};
    DocumentHandler handler;
    Document doc{&handler};
};

TEST_F(SaveTargets, noNotebookFormatOverwritesTheBackgroundPdf) {
    const fs::path pdf = dir.path / "lecture.pdf";
    linkPdf(doc, pdf);
    const std::string before = bytesOf(pdf);

    std::vector<std::unique_ptr<SaveHandler>> writers;
    writers.push_back(std::make_unique<SaveHandler>());
    writers.push_back(std::make_unique<XojExportHandler>());
    writers.push_back(std::make_unique<LegacyXoppExportHandler>());
    for (auto& writer: writers) {
        writer->prepareSave(&doc, pdf);
        writer->saveTo(pdf);
        EXPECT_NE(writer->getErrorMessage().find("background PDF"), std::string::npos) << writer->getErrorMessage();
        EXPECT_EQ(bytesOf(pdf), before);
    }
    SaveHandler saver;
    saver.prepareSave(&doc, pdf);
    EXPECT_NE(saver.saveAndReplace(fs::path(pdf) += ".tmp", {}), "");
    EXPECT_EQ(bytesOf(pdf), before);
}

TEST_F(SaveTargets, noWriterReplacesAPictureWhichTheDocumentLinks) {
    const fs::path picture = dir.path / "photo.png";
    writeImage(picture);
    BackgroundImage linked = attachedImage(picture);
    linked.setAttach(false);
    doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(300, 400));
    addImagePage(doc, linked);
    const std::string before = bytesOf(picture);
    fs::create_directories(dir.path / "sub");

    for (const auto& target: {picture, dir.path / "sub" / ".." / "photo.png"}) {
        SCOPED_TRACE(target);
        std::vector<std::unique_ptr<SaveHandler>> writers;
        writers.push_back(std::make_unique<SaveHandler>());
        writers.push_back(std::make_unique<XojExportHandler>());
        writers.push_back(std::make_unique<LegacyXoppExportHandler>());
        for (auto& writer: writers) {
            writer->prepareSave(&doc, target);
            EXPECT_NE(writer->saveAndReplace(fs::path(picture) += ".tmp", {}), "");
            EXPECT_EQ(bytesOf(picture), before);
        }
        EXPECT_THROW(ExportHelper::exportImg(OutputSource::headless(doc), target, "1", nullptr, 0, 0, 0,
                                             EXPORT_BACKGROUND_ALL),
                     std::exception);
        EXPECT_EQ(bytesOf(picture), before);
    }

    // A picture which is part of the document, or not in it any more, is not needed
    addImagePage(doc, attachedImage(picture));
    removeImage(doc, 1);
    SaveHandler saver;
    saver.prepareSave(&doc, picture);
    EXPECT_EQ(saver.saveAndReplace(fs::path(picture) += ".tmp", {}), "");
}

// The pictures next to a .xoj are parts of it
TEST_F(SaveTargets, noExportReplacesAPictureStoredNextToTheNotebook) {
    writeImage(dir.path / "photo.png");
    addImagePage(doc, attachedImage(dir.path / "photo.png"));
    XojExportHandler writer;
    writer.prepareSave(&doc, dir.path / "notes.xoj");
    writer.saveTo(dir.path / "notes.xoj");
    ASSERT_EQ(writer.getErrorMessage(), "");
    const fs::path sidecar = dir.path / "notes.xoj.bg_1.png";
    ASSERT_TRUE(fs::exists(sidecar));
    const std::string before = bytesOf(sidecar);

    const auto loaded = xoj::test::loadWithoutErrors(dir.path / "notes.xoj");
    EXPECT_THROW(ExportHelper::exportImg(OutputSource::headless(*loaded), sidecar, nullptr, nullptr, 0, 0, 0,
                                         EXPORT_BACKGROUND_ALL),
                 std::exception);
    EXPECT_EQ(bytesOf(sidecar), before);
}

#ifndef _WIN32
TEST_F(SaveTargets, noNumberedImageNameOverwritesTheBackgroundPdf) {
    const fs::path pdf = dir.path / "lecture.pdf";
    linkPdf(doc, pdf);
    const std::string before = bytesOf(pdf);
    for (const char* extension: {".png", ".svg"}) {
        // The second page of the export goes where the PDF is
        const fs::path second = dir.path / (std::string("out-2") + extension);
        fs::create_symlink(pdf, second);
        EXPECT_THROW(ExportHelper::exportImg(OutputSource::headless(doc), dir.path / (std::string("out") + extension),
                                             nullptr, nullptr, 0, 0, 0, EXPORT_BACKGROUND_ALL),
                     std::exception);
        EXPECT_EQ(bytesOf(pdf), before);
        EXPECT_FALSE(fs::exists(dir.path / (std::string("out-1") + extension))) << "nothing may be written";
        fs::remove(second);
    }
}

/// Makes every write beyond `bytes` fail, as a full disk does
struct FullDisk {
    rlimit old{};
    void (*oldHandler)(int);
    explicit FullDisk(rlim_t bytes) {
        oldHandler = std::signal(SIGXFSZ, SIG_IGN);
        getrlimit(RLIMIT_FSIZE, &old);
        rlimit limit{bytes, old.rlim_max};
        setrlimit(RLIMIT_FSIZE, &limit);
    }
    ~FullDisk() {
        setrlimit(RLIMIT_FSIZE, &old);
        std::signal(SIGXFSZ, oldHandler);
    }
};

TEST_F(SaveTargets, anEmergencySaveWhichFailsKeepsTheEarlierOne) {
    doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(300, 400));
    const fs::path file = Util::getConfigFile("emergencysave.xopp");
    std::ofstream(file) << "the only copy of an earlier crash";

    setEmergencyDocument(&doc);
    {
        FullDisk full(16);
        emergencySave();
    }
    setEmergencyDocument(nullptr);
    EXPECT_EQ(bytesOf(file), "the only copy of an earlier crash");
    EXPECT_FALSE(fs::exists(fs::path(file) += ".tmp"));

    setEmergencyDocument(&doc);
    emergencySave();
    setEmergencyDocument(nullptr);
    EXPECT_EQ(loadWithoutErrors(file)->getPageCount(), 1U);
    fs::remove(file);
}
#endif

/// A notebook with a PDF page is a ZIP: makes the uncompressed size of one entry larger than what it holds
void announceMore(const fs::path& zip, const std::string& entry) {
    std::string bytes = bytesOf(zip);
    int patched = 0;
    for (size_t at = bytes.find(entry); at != std::string::npos; at = bytes.find(entry, at + 1)) {
        size_t field = 0;
        if (at >= 30 && bytes.compare(at - 30, 4, "PK\x03\x04") == 0) {
            field = at - 30 + 22;  // Local header
        } else if (at >= 46 && bytes.compare(at - 46, 4, "PK\x01\x02") == 0) {
            field = at - 46 + 24;  // Central directory
        } else {
            continue;
        }
        bytes[field + 1] = static_cast<char>(bytes[field + 1] + 4);  // 1024 bytes more
        ++patched;
    }
    ASSERT_EQ(patched, 2);
    std::ofstream(zip, std::ios::binary) << bytes;
}

TEST_F(SaveTargets, anAttachmentShorterThanAnnouncedIsReportedAsDamaged) {
    const fs::path image = dir.path / "image.png";
    writeImage(image);
    writePdf(dir.path / "p.pdf");
    ASSERT_TRUE(doc.readPdf(dir.path / "p.pdf", true, true));
    addImagePage(doc, attachedImage(image));
    const fs::path notebook = dir.path / "a.xopp";
    save(doc, notebook);
    // Compressed, unlike what the program writes: the end of such an entry reads as nothing, not as an error
    const std::string png = xoj::test::readZipEntry(notebook, "attachments/bg_1.png");
    xoj::test::writeZipEntry(notebook, "attachments/bg_1.png", png + std::string(4000, 'a'));
    announceMore(notebook, "attachments/bg_1.png");

    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    loader.loadDocument(notebook);
    ASSERT_FALSE(errors.empty());
    EXPECT_NE(errors.front().find("damaged"), std::string::npos) << errors.front();
}

TEST_F(SaveTargets, anImageWhichIsNoLongerUsedLosesItsFile) {
    const fs::path image = dir.path / "image.png";
    writeImage(image);
    const fs::path notebook = dir.path / "a.xopp";
    addImagePage(doc, attachedImage(image));
    writeImage(image);
    addImagePage(doc, attachedImage(image));
    save(doc, notebook);
    ASSERT_TRUE(fs::exists(dir.path / "a.xopp.bg_1.png"));
    ASSERT_TRUE(fs::exists(dir.path / "a.xopp.bg_2.png"));
    // Looks like an attachment, but the document never wrote it
    std::ofstream(dir.path / "a.xopp.bg_7.png") << "the user's";

    removeImage(doc, 1);
    save(doc, notebook);
    EXPECT_TRUE(fs::exists(dir.path / "a.xopp.bg_1.png"));
    EXPECT_FALSE(fs::exists(dir.path / "a.xopp.bg_2.png"));

    removeImage(doc, 0);
    save(doc, notebook);
    EXPECT_FALSE(fs::exists(dir.path / "a.xopp.bg_1.png"));
    EXPECT_TRUE(fs::exists(dir.path / "a.xopp.bg_7.png"));
}

TEST_F(SaveTargets, theImageFilesOfALoadedNotebookAreKnown) {
    const fs::path image = dir.path / "image.png";
    writeImage(image);
    const fs::path notebook = dir.path / "a.xopp";
    addImagePage(doc, attachedImage(image));
    save(doc, notebook);

    auto loaded = loadWithoutErrors(notebook);
    removeImage(*loaded, 0);
    // Saved under another name first: the files of the old notebook are still its own
    save(*loaded, dir.path / "b.xopp");
    EXPECT_TRUE(fs::exists(dir.path / "a.xopp.bg_1.png"));

    loaded = loadWithoutErrors(notebook);
    removeImage(*loaded, 0);
    save(*loaded, notebook);
    EXPECT_FALSE(fs::exists(dir.path / "a.xopp.bg_1.png"));
}

TEST_F(SaveTargets, afterALoadWithErrorsNoImageFileIsRemoved) {
    const fs::path image = dir.path / "image.png";
    writeImage(image);
    const fs::path notebook = dir.path / "a.xopp";
    addImagePage(doc, attachedImage(image));
    writeImage(image);
    addImagePage(doc, attachedImage(image));
    save(doc, notebook);
    std::ofstream(dir.path / "a.xopp.bg_2.png") << "damaged";

    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    auto loaded = loader.loadDocument(notebook);
    ASSERT_FALSE(errors.empty());
    removeImage(*loaded, 0);
    removeImage(*loaded, 1);
    save(*loaded, notebook);
    EXPECT_TRUE(fs::exists(dir.path / "a.xopp.bg_1.png"));
    EXPECT_TRUE(fs::exists(dir.path / "a.xopp.bg_2.png"));
}

}  // namespace
