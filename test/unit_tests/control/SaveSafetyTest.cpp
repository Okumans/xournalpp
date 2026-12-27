/*
 * Xournal++
 *
 * What is on disk when saving fails or is interrupted
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtest/gtest.h>

#include "control/xojfile/SaveHandler.h"
#include "model/BackgroundImage.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/PageType.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"

#include "DocumentEdit.h"
#include "SaveTestUtils.h"
#include "filesystem.h"

using namespace xoj::test;

namespace {
/// Gives the page an image of one colour (0xRRGGBBAA) that is stored with the notebook
void setImageBackground(Document& doc, size_t page, const fs::path& dir, guint32 rgba) {
    GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, true, 8, 4, 4);
    gdk_pixbuf_fill(pixbuf, rgba);
    const fs::path source = dir / "source.png";
    ASSERT_TRUE(gdk_pixbuf_save(pixbuf, Util::toGFilename(source).c_str(), "png", nullptr, nullptr));
    g_object_unref(pixbuf);

    BackgroundImage img;
    img.loadFile(source, nullptr);
    img.setAttach(true);
    fs::remove(source);
    doc.getPage(page)->setBackgroundImage(xoj::test::writeTo(*doc.getPage(page)), img);
    doc.getPage(page)->setBackgroundType(xoj::test::writeTo(*doc.getPage(page)), PageType{PageTypeFormat::Image});
}

/// The colour of the image the page shows, as 0xRRGGBB
guint32 backgroundColour(const Document& doc, size_t page) {
    const GdkPixbuf* pixbuf = doc.getPage(page)->getBackgroundImage().getPixbuf();
    if (!pixbuf) {
        return 0;
    }
    const guchar* p = gdk_pixbuf_read_pixels(pixbuf);
    return static_cast<guint32>(p[0]) << 16 | static_cast<guint32>(p[1]) << 8 | p[2];
}

constexpr guint32 RED = 0xff0000ff;
constexpr guint32 BLUE = 0x0000ffff;

/// A saved notebook with a red image as the background of its page
struct ImageNotebook {
    TempDir dir;
    fs::path target = dir.path / "note.xopp";
    fs::path temp = dir.path / "note.xopp.tmp";
    DocumentHandler handler;
    Document doc{&handler};
    explicit ImageNotebook(const char* name): dir(name) {
        doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(100.0, 100.0));
        setImageBackground(doc, 0, dir.path, RED);
        save(doc, target);
    }
    guint32 colourOnDisk() const { return backgroundColour(*loadWithoutErrors(target), 0); }
};
}  // namespace

TEST(SaveSafety, AFailedRenameLeavesTheOldImagesWithTheOldNotebook) {
    ImageNotebook n("xopp_test_failed_rename_images");
    setImageBackground(n.doc, 0, n.dir.path, BLUE);

    SaveHandler saver;
    saver.prepareSave(&n.doc, n.target);
    saver.saveTo(n.temp);
    ASSERT_EQ(saver.getErrorMessage(), "");
    EXPECT_EQ(n.colourOnDisk(), 0xff0000U) << "a crash before the rename";

    EXPECT_NE(Util::replaceFile(n.temp, n.target, {}, [](const fs::path&, const fs::path&) { return false; }), "");
    EXPECT_EQ(n.colourOnDisk(), 0xff0000U);
}

namespace {
struct Replacement {
    TempDir dir{"xopp_test_replace_safely"};
    fs::path target = dir.path / "doc.xopp";
    fs::path fresh = dir.path / "doc.xopp.tmp";
    fs::path backup = dir.path / "doc.xopp~";
    Replacement() {
        std::ofstream(target) << "old";
        std::ofstream(fresh) << "new";
    }
};

std::string content(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
}  // namespace

TEST(SaveSafety, TheNameLeadsToACompleteFileAtEveryStepOfAReplacement) {
    for (const bool withBackup: {false, true}) {
        Replacement r;
        auto watched = [&](const fs::path& from, const fs::path& to) {
            EXPECT_EQ(content(r.target), "old") << "before moving " << from << " to " << to;
            const bool moved = Util::safeRenameFile(from, to);
            EXPECT_TRUE(fs::is_regular_file(r.target)) << "after moving " << from << " to " << to;
            return moved;
        };
        EXPECT_EQ(Util::replaceFile(r.fresh, r.target, withBackup ? r.backup : fs::path{}, watched), "");
        EXPECT_EQ(content(r.target), "new");
        EXPECT_FALSE(fs::exists(r.fresh));
        EXPECT_FALSE(fs::exists(r.backup));
    }
}

TEST(SaveSafety, ReplacingThroughASymlinkKeepsTheLink) {
    Replacement r;
    const fs::path link = r.dir.path / "link.xopp";
    std::error_code ec;
    fs::create_symlink(r.target.filename(), link, ec);
    if (ec) {
        GTEST_SKIP() << "no symlinks here: " << ec.message();
    }
    EXPECT_EQ(Util::replaceFile(r.fresh, link, fs::path(link) += "~"), "");
    EXPECT_TRUE(fs::is_symlink(link));
    EXPECT_EQ(content(r.target), "new");
    EXPECT_FALSE(fs::exists(fs::path(link) += "~"));
}

#ifndef _WIN32
TEST(SaveSafety, ReplacingKeepsThePermissions) {
    Replacement r;
    const auto perms = fs::perms::owner_read | fs::perms::owner_write;
    fs::permissions(r.target, perms);
    EXPECT_EQ(Util::replaceFile(r.fresh, r.target, {}), "");
    EXPECT_EQ(fs::status(r.target).permissions(), perms);
}
#endif

namespace {
/// The files next to the notebook, sorted
std::vector<std::string> filesIn(const fs::path& dir) {
    std::vector<std::string> res;
    for (const auto& entry: fs::directory_iterator(dir)) {
        res.emplace_back(entry.path().filename().string());
    }
    std::sort(res.begin(), res.end());
    return res;
}

bool refuse(const fs::path&, const fs::path&) { return false; }

std::string saveAndReplace(Document& doc, const fs::path& target, const fs::path& temp,
                           const std::function<bool(const fs::path&, const fs::path&)>& rename = Util::safeRenameFile) {
    SaveHandler saver;
    saver.prepareSave(&doc, target);
    const std::string error = saver.saveAndReplace(temp, fs::path(target) += "~", nullptr, rename);
    if (error.empty()) {
        saver.updateDocumentInfo(&doc);
    }
    return error;
}
}  // namespace

TEST(SaveSafety, ASaveThatFailsAtAnyStepLeavesTheFolderAsItWas) {
    ImageNotebook n("xopp_test_failed_save_folder");
    const std::vector<std::string> saved{"note.xopp", "note.xopp.bg_1.png"};
    ASSERT_EQ(filesIn(n.dir.path), saved);
    setImageBackground(n.doc, 0, n.dir.path, BLUE);

    // The rename of the notebook
    EXPECT_NE(saveAndReplace(n.doc, n.target, n.temp, refuse), "");
    EXPECT_EQ(filesIn(n.dir.path), saved);

    // Writing the notebook
    fs::create_directory(n.temp);
    EXPECT_NE(saveAndReplace(n.doc, n.target, n.temp), "");
    fs::remove(n.temp);
    EXPECT_EQ(filesIn(n.dir.path), saved);

    // The backup
    fs::create_directories(fs::path(n.target) += "~/in the way");
    EXPECT_NE(saveAndReplace(n.doc, n.target, n.temp), "");
    fs::remove_all(fs::path(n.target) += "~");
    EXPECT_EQ(filesIn(n.dir.path), saved);

    EXPECT_EQ(n.colourOnDisk(), 0xff0000U);
}

TEST(SaveSafety, ASaveLeavesOnlyTheImagesOfTheNewNotebook) {
    ImageNotebook n("xopp_test_replaced_images");
    for (const guint32 colour: {BLUE, RED, BLUE}) {
        setImageBackground(n.doc, 0, n.dir.path, colour);
        ASSERT_EQ(saveAndReplace(n.doc, n.target, n.temp), "");
        EXPECT_EQ(n.colourOnDisk(), colour >> 8);
        EXPECT_EQ(filesIn(n.dir.path).size(), 2U);
    }
    // An unchanged image keeps its file
    const auto files = filesIn(n.dir.path);
    ASSERT_EQ(saveAndReplace(n.doc, n.target, n.temp), "");
    EXPECT_EQ(filesIn(n.dir.path), files);
}

TEST(SaveSafety, FilesWhichOnlyLookLikeAttachmentsAreKept) {
    ImageNotebook n("xopp_test_lookalike_sidecars");
    // Names the application never gives a file: versions start at "_2" and have no leading zero
    const std::vector<const char*> others = {"note.xopp.bg_1_1.png",  "note.xopp.bg_1_0.png", "note.xopp.bg_1_007.png",
                                             "note.xopp.bg_1_02.png", "note.xopp.bg_1_.png",  "other.xopp.bg_1.png"};
    for (const char* name: others) {
        std::ofstream(n.dir.path / name) << "not ours";
    }
    setImageBackground(n.doc, 0, n.dir.path, BLUE);
    save(n.doc, n.target);

    for (const char* name: others) {
        EXPECT_TRUE(fs::exists(n.dir.path / name)) << name;
    }
    // The superseded image of the notebook is still removed
    EXPECT_FALSE(fs::exists(n.dir.path / "note.xopp.bg_1.png"));
}
