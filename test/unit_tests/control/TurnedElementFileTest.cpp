/*
 * Xournal++
 *
 * Turned, mirrored and sheared pictures, formulas and texts in a file, for this version and for versions which know no
 * matrix. Upstream 1.3.8 refuses the whole file if one of the attributes it asks for is missing: "left", "top",
 * "right" and "bottom" of a picture or a formula, "x" and "y" of a text.
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <fstream>
#include <map>
#include <memory>
#include <regex>
#include <string>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>

#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/Document.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "util/Matrix.h"
#include "util/OutputStream.h"

#include "DocumentEdit.h"
#include "KindElements.h"
#include "TempDir.h"
#include "TinyJpeg.h"
#include "filesystem.h"

namespace {

struct Turn {
    const char* name;
    xoj::util::Matrix matrix;
};

const std::vector<Turn>& turns() {
    static const std::vector<Turn> list = {
            {"turned by 30 degrees", {std::cos(M_PI / 6), 0.5, -0.5, std::cos(M_PI / 6), {200, 100}}},
            {"turned by a quarter", {0, 1, -1, 0, {200, 100}}},
            {"turned by a half", {-1, 0, 0, -1, {200, 100}}},
            {"mirrored", {-1, 0, 0, 1, {200, 100}}},
            {"sheared", {1, 0, 0.5, 1, {200, 100}}},
            {"mirrored top to bottom", {1, 0, 0, -1, {200, 100}}},
    };
    return list;
}

std::string tinyPng() {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 4, 2);
    std::string data;
    cairo_surface_write_to_png_stream(
            surface,
            [](void* out, const unsigned char* bytes, unsigned int length) {
                static_cast<std::string*>(out)->append(reinterpret_cast<const char*>(bytes), length);
                return CAIRO_STATUS_SUCCESS;
            },
            &data);
    cairo_surface_destroy(surface);
    return data;
}

/// A picture, a formula and a text with the transformation
std::unique_ptr<Document> documentWith(const xoj::util::Matrix& m) {
    auto image = std::make_unique<Image>();
    image->setImage(xoj::test::makeTinyJpeg(false));
    image->setTransformation(m);

    auto formula = std::make_unique<TexImage>();
    formula->setText("x^2");
    EXPECT_TRUE(formula->loadData(tinyPng()));
    formula->setTransformation(m);

    auto text = xoj::test::kindText("two words", Color(0xff101010U));
    text->setTransformation(m);

    auto doc = std::make_unique<Document>(nullptr);
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    auto* layer = page->getSelectedLayer();
    layer->addElement(xoj::test::writeTo(*layer), std::move(image));
    layer->addElement(xoj::test::writeTo(*layer), std::move(formula));
    layer->addElement(xoj::test::writeTo(*layer), std::move(text));
    doc->addPage(xoj::test::writeTo(*doc), page);
    return doc;
}

struct StringOutput: OutputStream {
    std::string data;
    using OutputStream::write;
    void write(const char* d, size_t n) override { data.append(d, n); }
    void close() override {}
};

template <class Handler>
std::string written(const Document& doc, const fs::path& target) {
    Handler handler;
    handler.prepareSave(&doc, target);
    StringOutput out;
    handler.saveTo(&out);
    EXPECT_EQ(handler.getErrorMessage(), "");
    return out.data;
}

/// The attributes of the only tag of this name
std::map<std::string, std::string> attributesOf(const std::string& xml, const std::string& tag) {
    std::smatch found;
    std::map<std::string, std::string> result;
    if (!std::regex_search(xml, found, std::regex("<" + tag + " ([^>]*)>"))) {
        ADD_FAILURE() << "no <" << tag << "> in the file";
        return result;
    }
    const std::string all = found[1];
    const std::regex attribute("([a-z_.]+)=\"([^\"]*)\"");
    for (auto it = std::sregex_iterator(all.begin(), all.end(), attribute); it != std::sregex_iterator(); ++it) {
        result[(*it)[1]] = (*it)[2];
    }
    return result;
}

double number(const std::map<std::string, std::string>& attributes, const char* name) {
    const auto it = attributes.find(name);
    if (it == attributes.end()) {
        ADD_FAILURE() << "attribute \"" << name << "\" is missing: 1.3.8 refuses such a file";
        return std::nan("");
    }
    return std::stod(it->second);
}

/// The elements of the document in their order: picture, formula, text
std::vector<const RectangularElement*> elementsOf(const Document& doc) {
    std::vector<const RectangularElement*> result;
    for (auto const& e: doc.getPage(0)->getLayersView()[0]->getElementsView()) {
        result.push_back(dynamic_cast<const RectangularElement*>(e));
    }
    return result;
}

void expectSameMatrix(const xoj::util::Matrix& a, const xoj::util::Matrix& b) {
    EXPECT_NEAR(a.xx, b.xx, 1e-6);
    EXPECT_NEAR(a.yx, b.yx, 1e-6);
    EXPECT_NEAR(a.xy, b.xy, 1e-6);
    EXPECT_NEAR(a.yy, b.yy, 1e-6);
    EXPECT_NEAR(a.shift.x, b.shift.x, 1e-6);
    EXPECT_NEAR(a.shift.y, b.shift.y, 1e-6);
}

/// What 1.3.8 asks for is there: the upright box around a picture or formula, the first corner of a text
void expectReadableWithoutMatrix(const std::string& xml, const Document& doc) {
    const auto elements = elementsOf(doc);
    const char* pictures[] = {"image", "teximage"};
    for (size_t i = 0; i < 2; i++) {
        SCOPED_TRACE(pictures[i]);
        const auto attributes = attributesOf(xml, pictures[i]);
        const auto box = elements[i]->getBoundingBox();
        EXPECT_NEAR(number(attributes, "left"), box.x, 1e-4);
        EXPECT_NEAR(number(attributes, "top"), box.y, 1e-4);
        EXPECT_NEAR(number(attributes, "right"), box.x + box.width, 1e-4);
        EXPECT_NEAR(number(attributes, "bottom"), box.y + box.height, 1e-4);
    }
    const auto attributes = attributesOf(xml, "text");
    // Not its box, which depends on the fonts of this computer: the same document gives the same file everywhere
    const auto& origin = static_cast<const Text*>(elements[2])->getTransformation().shift;
    EXPECT_NEAR(number(attributes, "x"), origin.x, 1e-4);
    EXPECT_NEAR(number(attributes, "y"), origin.y, 1e-4);
}

}  // namespace

TEST(TurnedElementFile, hasWhatVersionsWithoutAMatrixAskFor) {
    xoj::test::TempDir tmp;
    for (const auto& turn: turns()) {
        SCOPED_TRACE(turn.name);
        const auto doc = documentWith(turn.matrix);
        expectReadableWithoutMatrix(written<SaveHandler>(*doc, tmp.path() / "a.xopp"), *doc);
        expectReadableWithoutMatrix(written<XojExportHandler>(*doc, tmp.path() / "a.xoj"), *doc);
    }
}

TEST(TurnedElementFile, loadsAsItWas) {
    xoj::test::TempDir tmp;
    for (const auto& turn: turns()) {
        SCOPED_TRACE(turn.name);
        const auto doc = documentWith(turn.matrix);
        const fs::path file = tmp.path() / "a.xopp";
        std::ofstream(file, std::ios::binary) << written<SaveHandler>(*doc, file);
        const auto loaded = LoadHandler().loadDocument(file);
        ASSERT_TRUE(loaded);
        const auto elements = elementsOf(*loaded);
        ASSERT_EQ(elements.size(), 3U);
        for (const auto* e: elements) {
            ASSERT_TRUE(e);
            expectSameMatrix(e->getTransformation(), turn.matrix);
        }
    }
}

/// Files saved before have the matrix only: they load as before, and the next save adds what was missing
TEST(TurnedElementFile, anOlderFileWithTheMatrixOnlyIsRepairedBySaving) {
    xoj::test::TempDir tmp;
    const xoj::util::Matrix m{0, 1, -1, 0, {200, 100}};
    const auto doc = documentWith(m);
    const fs::path file = tmp.path() / "old.xopp";
    const std::string current = written<SaveHandler>(*doc, file);
    const std::string old =
            std::regex_replace(current, std::regex(" (left|top|right|bottom|x|y)=\"[^\"]*\"(?=[^<>]*>)"), "");
    ASSERT_EQ(old.find(" left="), std::string::npos);
    std::ofstream(file, std::ios::binary) << old;

    const auto loaded = LoadHandler().loadDocument(file);
    ASSERT_TRUE(loaded);
    const auto elements = elementsOf(*loaded);
    ASSERT_EQ(elements.size(), 3U);
    for (const auto* e: elements) {
        ASSERT_TRUE(e);
        expectSameMatrix(e->getTransformation(), m);
    }
    const std::string again = written<SaveHandler>(*loaded, file);
    expectReadableWithoutMatrix(again, *loaded);
}

/// A picture without content is left out. What it said about its place or size is not for the picture after it
TEST(TurnedElementFile, aPictureWithoutContentDoesNotMoveTheNextOne) {
    xoj::test::TempDir tmp;
    const xoj::util::Matrix m{0, 1, -1, 0, {200, 100}};
    const auto doc = documentWith(m);
    const fs::path file = tmp.path() / "a.xopp";
    const std::string current = written<SaveHandler>(*doc, file);
    const size_t picture = current.find("<image ");
    ASSERT_NE(picture, std::string::npos);

    // As an old file has it: the sides only
    std::string old = current;
    old.insert(picture, "<image left=\"1\" top=\"2\" right=\"3\" bottom=\"4\"></image>\n");
    std::ofstream(file, std::ios::binary) << old;
    auto loaded = LoadHandler().loadDocument(file);
    ASSERT_TRUE(loaded);
    auto elements = elementsOf(*loaded);
    ASSERT_EQ(elements.size(), 3U);
    expectSameMatrix(elements[0]->getTransformation(), m);

    // A size said by an empty picture does not stretch an old picture which says none
    old = std::regex_replace(current, std::regex("(<image [^>]*?) matrix=\"[^\"]*\""), "$1");
    old = std::regex_replace(old, std::regex("(<image [^>]*?) natural_size=\"[^\"]*\""), "$1");
    const size_t plain = old.find("<image ");
    old.insert(plain, "<image matrix=\"1 0 0 1 0 0\" natural_size=\"1000 1000\"></image>\n");
    std::ofstream(file, std::ios::binary) << old;
    loaded = LoadHandler().loadDocument(file);
    ASSERT_TRUE(loaded);
    elements = elementsOf(*loaded);
    ASSERT_EQ(elements.size(), 3U);
    const auto box = elements[0]->getBoundingBox();
    const auto was = elementsOf(*doc)[0]->getBoundingBox();
    EXPECT_NEAR(box.x, was.x, 1e-6);
    EXPECT_NEAR(box.y, was.y, 1e-6);
    EXPECT_NEAR(box.width, was.width, 1e-6);
    EXPECT_NEAR(box.height, was.height, 1e-6);
}
