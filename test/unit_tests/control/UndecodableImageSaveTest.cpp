/*
 * Xournal++
 *
 * A picture which cannot be decoded must not abort a save or an export, and must not get lost
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <memory>
#include <string>

#include <gtest/gtest.h>
#include <zlib.h>

#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/Document.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/XojPage.h"

#include "SaveTestUtils.h"

namespace {
/// The header of a BMP without its pixels
const std::string DAMAGED_BMP("BM\x36\x0c\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\x20\0\0\0\x20\0\0\0\x01\0\x18\0", 30);
const std::string NOT_A_PICTURE = "not a picture at all";

std::unique_ptr<Document> loadWithImage(const fs::path& path, const std::string& bytes) {
    gchar* b64 = g_base64_encode(reinterpret_cast<const guchar*>(bytes.data()), bytes.size());
    const std::string xml = std::string("<?xml version=\"1.0\" standalone=\"no\"?>\n<xournal creator=\"test\" "
                                        "fileversion=\"4\">\n<page width=\"595\" height=\"842\"><background "
                                        "type=\"solid\" color=\"#ffffffff\" style=\"plain\"/><layer><image "
                                        "left=\"10\" top=\"10\" right=\"110\" bottom=\"110\">") +
                            b64 + "</image></layer></page>\n</xournal>\n";
    g_free(b64);
    gzFile f = gzopen(path.string().c_str(), "wb");
    gzwrite(f, xml.data(), static_cast<unsigned>(xml.size()));
    gzclose(f);

    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    return loader.loadDocument(path);
}

const Image* imageOf(const Document& doc) {
    const auto& elements = doc.getPage(0)->getLayersView().front()->getElementsView();
    for (const Element* e: elements) {
        return dynamic_cast<const Image*>(e);
    }
    return nullptr;
}

struct UndecodableImageSave: public ::testing::TestWithParam<std::string> {};
}  // namespace

TEST_P(UndecodableImageSave, savingKeepsTheOriginalBytes) {
    xoj::test::TempDir dir("xoj-undecodable-save");
    auto doc = loadWithImage(dir.path / "source.xopp", GetParam());
    ASSERT_TRUE(doc);
    ASSERT_NE(imageOf(*doc), nullptr);

    const auto target = dir.path / "resaved.xopp";
    xoj::test::save(*doc, target);

    auto reloaded = xoj::test::loadWithoutErrors(target);
    ASSERT_TRUE(reloaded);
    const Image* image = imageOf(*reloaded);
    ASSERT_NE(image, nullptr);
    ASSERT_TRUE(image->hasData());
    EXPECT_EQ(image->getBinaryData(), GetParam());
}

TEST_P(UndecodableImageSave, xojExportFailsWithAMessageAndWritesNothing) {
    xoj::test::TempDir dir("xoj-undecodable-export");
    auto doc = loadWithImage(dir.path / "source.xopp", GetParam());
    ASSERT_TRUE(doc);

    const auto target = dir.path / "old.xoj";
    std::ofstream(target) << "an earlier export";

    XojExportHandler handler;
    handler.prepareSave(doc.get(), target);
    handler.saveTo(target);

    EXPECT_NE(handler.getErrorMessage().find("page 1"), std::string::npos) << handler.getErrorMessage();
    EXPECT_EQ(fs::file_size(target), std::string("an earlier export").size());
}

INSTANTIATE_TEST_SUITE_P(Pictures, UndecodableImageSave, ::testing::Values(DAMAGED_BMP, NOT_A_PICTURE));
