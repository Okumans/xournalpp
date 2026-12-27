/*
 * Xournal++
 *
 * Unit tests for FileFingerprint, backup retention on overwrite, and pre-replace abort
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtest/gtest.h>

#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "model/BackgroundImage.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/PageType.h"
#include "model/XojPage.h"
#include "util/FileFingerprint.h"
#include "util/PathUtil.h"

#include "DocumentEdit.h"
#include "SaveTestUtils.h"
#include "filesystem.h"

using namespace xoj::test;

namespace {

std::string bytesOf(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void writeBytes(const fs::path& p, const std::string& data) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
}

void bumpMtime(const fs::path& p, std::chrono::seconds delta = std::chrono::seconds(10)) {
    fs::last_write_time(p, fs::last_write_time(p) + delta);
}

void setAttachedImage(Document& doc, size_t page, const fs::path& dir, guint32 rgba) {
    GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, true, 8, 4, 4);
    gdk_pixbuf_fill(pixbuf, rgba);
    const fs::path source = dir / "img_src.png";
    ASSERT_TRUE(gdk_pixbuf_save(pixbuf, Util::toGFilename(source).c_str(), "png", nullptr, nullptr));
    g_object_unref(pixbuf);

    BackgroundImage img;
    img.loadFile(source, nullptr);
    img.setAttach(true);
    fs::remove(source);
    doc.getPage(page)->setBackgroundImage(xoj::test::writeTo(*doc.getPage(page)), img);
    doc.getPage(page)->setBackgroundType(xoj::test::writeTo(*doc.getPage(page)), PageType{PageTypeFormat::Image});
}

}  // namespace

TEST(ExternalChange, FingerprintDetectsUnchangedTouchedChangedAndDeleted) {
    TempDir dir("xopp_unit_fingerprint");
    const fs::path file = dir.path / "note.xopp";

    EXPECT_FALSE(Util::FileFingerprint::read(file).has_value());

    writeBytes(file, "hello world 1234");
    const auto fp = Util::FileFingerprint::read(file);
    ASSERT_TRUE(fp.has_value());
    EXPECT_EQ(fp->size, 16U);
    EXPECT_EQ(fp->sha256.size(), 64U);

    // 1. Unchanged
    EXPECT_EQ(fp->compare(file).match, Util::FileFingerprint::Match::Unchanged);

    // 2. Touched only (different mtime, identical content)
    bumpMtime(file, std::chrono::seconds(30));
    EXPECT_EQ(fp->compare(file).match, Util::FileFingerprint::Match::Unchanged);

    // 3. Same size, different content
    writeBytes(file, "hello world 9999");
    bumpMtime(file, std::chrono::seconds(60));
    EXPECT_EQ(fp->compare(file).match, Util::FileFingerprint::Match::Changed);

    // 4. Different size
    writeBytes(file, "shorter");
    EXPECT_EQ(fp->compare(file).match, Util::FileFingerprint::Match::Changed);

    // 5. Deleted
    fs::remove(file);
    EXPECT_EQ(fp->compare(file).match, Util::FileFingerprint::Match::Missing);
}

#ifndef _WIN32
TEST(ExternalChange, FingerprintFollowsSymlinks) {
    TempDir dir("xopp_unit_fingerprint_symlink");
    const fs::path realFile = dir.path / "real.xopp";
    const fs::path linkFile = dir.path / "link.xopp";
    writeBytes(realFile, "version-one");
    std::error_code ec;
    fs::create_symlink(realFile.filename(), linkFile, ec);
    if (ec) {
        GTEST_SKIP() << "no symlinks here: " << ec.message();
    }

    const auto fp = Util::FileFingerprint::read(linkFile);
    ASSERT_TRUE(fp.has_value());
    EXPECT_EQ(fp->compare(linkFile).match, Util::FileFingerprint::Match::Unchanged);

    bumpMtime(realFile, std::chrono::seconds(20));
    EXPECT_EQ(fp->compare(linkFile).match, Util::FileFingerprint::Match::Unchanged);

    writeBytes(realFile, "version-two");
    bumpMtime(realFile, std::chrono::seconds(40));
    EXPECT_EQ(fp->compare(linkFile).match, Util::FileFingerprint::Match::Changed);
}
#endif

TEST(ExternalChange, ReplaceFileCanRetainBackupOnOverwrite) {
    TempDir dir("xopp_unit_retain_backup");
    const fs::path target = dir.path / "doc.xopp";
    const fs::path fresh = dir.path / "doc.xopp.tmp";
    const fs::path backup = dir.path / "doc.xopp~";
    writeBytes(target, "external-version");
    writeBytes(fresh, "my-version");

    // Failed rename cleans up backup even with retainBackup = true
    EXPECT_NE(Util::replaceFile(
                      fresh, target, backup, [](const fs::path&, const fs::path&) { return false; },
                      /*retainBackup=*/true),
              "");
    EXPECT_EQ(bytesOf(target), "external-version");
    EXPECT_FALSE(fs::exists(backup));

    // Successful rename retains backup with exact external bytes
    writeBytes(fresh, "my-version");
    EXPECT_EQ(Util::replaceFile(fresh, target, backup, Util::safeRenameFile, /*retainBackup=*/true), "");
    EXPECT_EQ(bytesOf(target), "my-version");
    ASSERT_TRUE(fs::exists(backup));
    EXPECT_EQ(bytesOf(backup), "external-version");
    EXPECT_FALSE(fs::exists(fresh));
}

TEST(ExternalChange, SaveAndReplaceAbortsCleanlyWhenBeforeReplaceRejects) {
    TempDir dir("xopp_unit_before_replace");
    const fs::path target = dir.path / "note.xopp";
    const fs::path temp = dir.path / "note.xopp.tmp";
    DocumentHandler handler;
    Document doc(&handler);
    doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(100.0, 100.0));
    setAttachedImage(doc, 0, dir.path, 0xff0000ff);
    save(doc, target);
    const std::string originalBytes = bytesOf(target);
    ASSERT_TRUE(fs::exists(dir.path / "note.xopp.bg_1.png"));

    // Change background image to blue, then abort right before replace
    setAttachedImage(doc, 0, dir.path, 0x0000ffff);
    SaveHandler saver;
    saver.prepareSave(&doc, target);
    const std::string abortMsg = saver.saveAndReplace(temp, fs::path(target) += "~", nullptr, Util::safeRenameFile,
                                                      false, []() -> std::string { return "external-change"; });
    EXPECT_EQ(abortMsg, "external-change");
    EXPECT_EQ(bytesOf(target), originalBytes);
    EXPECT_FALSE(fs::exists(temp));
    EXPECT_TRUE(fs::exists(dir.path / "note.xopp.bg_1.png"));
    EXPECT_FALSE(fs::exists(dir.path / "note.xopp.bg_1_2.png"));
}

TEST(ExternalChange, SaveAndReplaceWithRetainBackupPreservesSidecarsOfBackedUpVersion) {
    TempDir dir("xopp_unit_retain_sidecars");
    const fs::path target = dir.path / "note.xopp";
    const fs::path temp = dir.path / "note.xopp.tmp";
    const fs::path backup = dir.path / "note.xopp~";
    DocumentHandler handler;
    Document doc(&handler);
    doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(100.0, 100.0));
    setAttachedImage(doc, 0, dir.path, 0xff0000ff);
    save(doc, target);
    const std::string externalBytes = bytesOf(target);
    ASSERT_TRUE(fs::exists(dir.path / "note.xopp.bg_1.png"));

    setAttachedImage(doc, 0, dir.path, 0x0000ffff);
    SaveHandler saver;
    saver.prepareSave(&doc, target);
    EXPECT_EQ(saver.saveAndReplace(temp, backup, nullptr, Util::safeRenameFile, /*retainBackup=*/true), "");
    ASSERT_TRUE(fs::exists(backup));
    EXPECT_EQ(bytesOf(backup), externalBytes);
    // Old sidecar stays so the backed-up notebook still has its image if renamed back
    EXPECT_TRUE(fs::exists(dir.path / "note.xopp.bg_1.png"));
    EXPECT_TRUE(fs::exists(dir.path / "note.xopp.bg_1_2.png"));
}

TEST(ExternalChange, LoadHandlerRecordsFingerprintForEditableNotebooksOnly) {
    TempDir dir("xopp_unit_load_fingerprint");
    const fs::path xopp = dir.path / "editable.xopp";
    const fs::path xojV1 = dir.path / "legacy.xoj";
    const fs::path xojV4 = dir.path / "modern.xoj";

    DocumentHandler handler;
    Document doc(&handler);
    doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(100.0, 100.0));
    save(doc, xopp);
    save(doc, xojV4);
    writeBytes(xojV1, "<?xml version=\"1.0\"?><xournal creator=\"Xournal 0.4.8\" fileversion=\"1\">"
                      "<title>Legacy</title><page width=\"100\" height=\"100\">"
                      "<background type=\"solid\" color=\"white\" style=\"plain\"/><layer/></page></xournal>");

    {
        LoadHandler loader;
        auto loaded = loader.loadDocument(xopp);
        ASSERT_TRUE(loaded->getDiskFingerprint().has_value());
        EXPECT_EQ(loaded->getDiskFingerprint()->compare(xopp).match, Util::FileFingerprint::Match::Unchanged);
    }
    {
        LoadHandler loader;
        auto loaded = loader.loadDocument(xojV4);
        ASSERT_TRUE(loaded->getDiskFingerprint().has_value());
        EXPECT_EQ(loaded->getDiskFingerprint()->compare(xojV4).match, Util::FileFingerprint::Match::Unchanged);
    }
    {
        LoadHandler loader;
        auto loaded = loader.loadDocument(xojV1);
        EXPECT_TRUE(loaded->getFilepath().empty());
        EXPECT_FALSE(loaded->getDiskFingerprint().has_value());
    }
}
