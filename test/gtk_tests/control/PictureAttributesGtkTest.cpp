/*
 * Xournal++
 *
 * A picture with attributes `element.*`, which this version does not know: elements of plugins will be such pictures.
 * test/files/tests-of-today holds the files and the clipboard as today's version writes them after moving, stretching,
 * turning, mirroring and pasting. Later readers must accept them: do not write them anew with a later writer.
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <fstream>
#include <memory>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../../unit_tests/control/AllElementKinds.h"
#include "../../unit_tests/control/OpenableBy138.h"
#include "model/Image.h"
#include "util/PathUtil.h"

#include "PlainPagesFixture.h"

namespace {

const xoj::Extras::List ELEMENT_ATTRIBUTES = {{"element.asked", "2 1.5"},
                                              {"element.kind", "sticky/note"},
                                              {"element.look.later", "<&> \"q\" h\xc3\xa9"},
                                              {"element.place", "2 0 0 2 0 0"},
                                              {"element.size", "2 1.5"},
                                              {"element.version", "2"},
                                              {"group", "9f3c0a17d2b84e61 41d207be90c3aa58"},
                                              {"plugin.sticky", "{\"text\":\"Ask before the exam\"}"}};

fs::path fileOfToday(const std::string& name) { return fs::path(GET_TESTFILE(u8"tests-of-today")) / name; }

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream content;
    content << in.rdbuf();
    return content.str();
}

/// The same text, but that numbers may differ in their last digits: sine and cosine are not the same everywhere
bool sameButForRounding(const std::string& a, const std::string& b) {
    const char* p = a.c_str();
    const char* q = b.c_str();
    while (*p && *q) {
        if (g_ascii_isdigit(*p) && g_ascii_isdigit(*q)) {
            char* endP = nullptr;
            char* endQ = nullptr;
            const double x = g_ascii_strtod(p, &endP);
            const double y = g_ascii_strtod(q, &endQ);
            if (x != y && !(std::abs(x - y) < 1e-5)) {
                return false;
            }
            p = endP;
            q = endQ;
        } else if (*p++ != *q++) {
            return false;
        }
    }
    return *p == *q;
}

/// The kept files of turned and mirrored pictures are of a version which wrote no sides beside `matrix`. They stay,
/// for later versions have to read them; what is written now is compared without the sides
std::string withoutSidesBesideAMatrix(const std::string& xml) {
    return std::regex_replace(
            xml, std::regex(" left=\"[^\"]*\" top=\"[^\"]*\" right=\"[^\"]*\" bottom=\"[^\"]*\"(?= matrix=)"), "");
}

const Image& pictureIn(const Element* e) { return *static_cast<const Image*>(e); }

class PictureAttributesGtk: public ::testing::Test, protected xoj::test::PlainPagesFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUpPages();
        freshPages();
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    /// 160 x 120 points at (200, 200)
    Element* putPicture() {
        auto image = std::make_unique<Image>();
        image->setImage(xoj::test::decodeBase64(xoj::test::PNG_4X3));
        image->setNaturalSize({4, 3});
        image->setTransformation(xoj::util::Matrix{40, 0, 0, 40, {0, 0}});
        image->setExtras(xoj::Extras(ELEMENT_ATTRIBUTES));
        return put(std::move(image), 200, 200);
    }

    /// The only picture of the file has the attributes, and is the one of the page
    void expectReadsAs(const std::string& xml, const Image& wanted) {
        const fs::path file = fs::path(PROJECT_BINARY_DIR) / "picture-attributes-read.xopp";
        std::ofstream(file, std::ios::binary) << xml;
        std::vector<std::string> messages;
        auto doc = LoadHandler(&messages).loadDocument(file);
        fs::remove(file);
        EXPECT_TRUE(messages.empty()) << messages.front();
        const auto elements = doc->getPage(0)->getLayersView()[0]->getElementsView().clone();
        ASSERT_EQ(elements.size(), 1U);
        const Element* e = *elements.begin();
        ASSERT_EQ(e->getType(), ELEMENT_IMAGE);
        EXPECT_EQ(e->getExtras().get(), ELEMENT_ATTRIBUTES);
        const auto& picture = pictureIn(e);
        EXPECT_EQ(*picture.getSharedData(), *wanted.getSharedData());
        const auto& is = picture.getTransformation();
        const auto& was = wanted.getTransformation();
        EXPECT_NEAR(is.xx, was.xx, 1e-5);
        EXPECT_NEAR(is.yx, was.yx, 1e-5);
        EXPECT_NEAR(is.xy, was.xy, 1e-5);
        EXPECT_NEAR(is.yy, was.yy, 1e-5);
        EXPECT_NEAR(is.shift.x, was.shift.x, 1e-5);
        EXPECT_NEAR(is.shift.y, was.shift.y, 1e-5);
    }

    /// The page as saved now is the file `name`. Returns what the file holds
    std::string expectSavedAs(const std::string& name) {
        const std::string xml = savedXml();
        const std::string wanted = read(fileOfToday(name));
        const bool keptWithoutSides = wanted.find(" matrix=") != std::string::npos;
        if (keptWithoutSides) {
            EXPECT_NE(xml, withoutSidesBesideAMatrix(xml)) << "1.3.8 needs the sides";
        }
        if (!sameButForRounding(keptWithoutSides ? withoutSidesBesideAMatrix(xml) : xml, wanted)) {
            const fs::path copy = fs::path(PROJECT_BINARY_DIR) / name;
            std::ofstream(copy, std::ios::binary) << xml;
            ADD_FAILURE() << "differs from " << fileOfToday(name) << ", written to " << copy;
        }
        return wanted;
    }

    /// expectSavedAs(), and the file reads as the picture is now
    void expectFileOfToday(const std::string& name) {
        SCOPED_TRACE(name);
        const auto elements = elementsOf(page);
        ASSERT_EQ(elements.size(), 1U);
        expectReadsAs(expectSavedAs(name), pictureIn(elements.front()));
    }

    /// Makes the picture, drags it, and looks at the file. Then undo, which gives the file as made
    void dragged(const std::string& name, const xoj::test::DragOfSelection& how) {
        freshPages();
        Element* e = putPicture();
        const std::string before = savedXml();
        select({e});
        drag(how);
        control->clearSelectionEndText();
        pump();
        expectFileOfToday(name);
        control->getUndoRedoHandler()->undo();
        EXPECT_EQ(savedXml(), before) << name;
    }
};

}  // namespace

TEST_F(PictureAttributesGtk, asMade) {
    putPicture();
    expectFileOfToday("picture.xopp");
}

TEST_F(PictureAttributesGtk, moved) { dragged("picture-moved.xopp", xoj::test::MOVED); }
TEST_F(PictureAttributesGtk, stretched) { dragged("picture-stretched.xopp", xoj::test::STRETCHED); }

TEST_F(PictureAttributesGtk, turned) { dragged("picture-turned.xopp", xoj::test::TURNED); }

TEST_F(PictureAttributesGtk, mirrored) { dragged("picture-mirrored.xopp", xoj::test::MIRRORED); }

/// Saved with its matrix. The kept file is of a version which saved it as an upright picture: it still reads as that
TEST_F(PictureAttributesGtk, mirroredTopToBottomStaysMirrored) {
    Element* e = putPicture();
    select({e});
    drag(xoj::test::UPSIDE_DOWN);
    control->clearSelectionEndText();
    pump();
    const Image& made = pictureIn(elementsOf(page).front());
    ASSERT_LT(made.getTransformation().yy, 0);
    const std::string xml = savedXml();
    expectReadsAs(xml, made);
    EXPECT_NE(xml.find("element.kind=\"sticky/note\""), std::string::npos);
    const std::string kept = read(fileOfToday("picture-upside-down.xopp"));
    const std::string asKept = std::regex_replace(xml, std::regex(" matrix=\"[^\"]*\""), "");
    EXPECT_TRUE(sameButForRounding(asKept, kept));
    auto doc = LoadHandler().loadDocument(fileOfToday("picture-upside-down.xopp"));
    ASSERT_TRUE(doc);
    const auto elements = doc->getPage(0)->getLayersView()[0]->getElementsView().clone();
    ASSERT_EQ(elements.size(), 1U);
    EXPECT_GT(pictureIn(*elements.begin()).getTransformation().yy, 0);
}

TEST_F(PictureAttributesGtk, pasted) {
    Element* e = putPicture();
    select({e});
    const std::string bytes = bytesOfSelection();
    control->clearSelectionEndText();
    edit([&](const DocumentWrite& write) { page->getSelectedLayer()->removeElement(write, e); });
    pasteBytes(bytes);
    control->clearSelectionEndText();
    pump();
    // Where a paste lands depends on the window: put where the other files have it
    ASSERT_EQ(elementsOf(page).size(), 1U);
    Element* pasted = page->getSelectedLayer()->getElements().front().get();
    const auto box = pasted->getBoundingBox();
    pasted->move(200 - box.x, 200 - box.y);
    expectFileOfToday("picture-pasted.xopp");
}

/// What today's Edit > Copy puts into the clipboard comes back with every attribute
TEST_F(PictureAttributesGtk, copiedAndPasted) {
    Element* e = putPicture();
    select({e});
    const std::string bytes = bytesOfSelection();
    control->clearSelectionEndText();
    for (const auto& [name, value]: ELEMENT_ATTRIBUTES) {
        EXPECT_NE(bytes.find(name), std::string::npos) << name;
    }
    pasteBytes(bytes);
    control->clearSelectionEndText();
    const auto elements = elementsOf(page);
    ASSERT_EQ(elements.size(), 2U);
    EXPECT_EQ(elements[1]->getExtras().get(), ELEMENT_ATTRIBUTES);
    EXPECT_EQ(*pictureIn(elements[1]).getSharedData(), *pictureIn(e).getSharedData());
}

/// The other direction: the bytes of a clipboard as they were kept, from today's version or a later one which writes
/// an element as "Image" with its attributes
TEST_F(PictureAttributesGtk, theKeptClipboardPastes) {
    const std::string bytes = read(fileOfToday("clipboard-picture.bin"));
    if (bytes.empty()) {
        Element* e = putPicture();
        select({e});
        const fs::path copy = fs::path(PROJECT_BINARY_DIR) / "clipboard-picture.bin";
        std::ofstream(copy, std::ios::binary) << bytesOfSelection();
        FAIL() << fileOfToday("clipboard-picture.bin") << " is not there; written to " << copy;
    }
    pasteBytes(bytes);
    control->clearSelectionEndText();
    const auto elements = elementsOf(page);
    ASSERT_EQ(elements.size(), 1U);
    ASSERT_EQ(elements[0]->getType(), ELEMENT_IMAGE);
    EXPECT_EQ(elements[0]->getExtras().get(), ELEMENT_ATTRIBUTES);
    EXPECT_EQ(*pictureIn(elements[0]).getSharedData(), xoj::test::decodeBase64(xoj::test::PNG_4X3));
    EXPECT_NEAR(elements[0]->getBoundingBox().width, 160, 1e-6);
    EXPECT_NEAR(elements[0]->getBoundingBox().height, 120, 1e-6);
}
