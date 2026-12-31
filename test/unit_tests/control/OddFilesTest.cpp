/*
 * Xournal++
 *
 * Small cases of loading which a new attribute on elements (`group`) meets: a damaged stroke which is split, an
 * attribute given twice, line ends of Windows, and the numbers 6, 7 and 8 of the file.
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "model/Document.h"
#include "model/Element.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"

#include "TempDir.h"
#include "XoppXml.h"
#include "filesystem.h"

namespace {

using Extras = xoj::Extras::List;

std::string document(const std::string& elements, int number = 7) {
    return "<?xml version=\"1.0\" standalone=\"no\"?>\n<xournal creator=\"x\" fileversion=\"" + std::to_string(number) +
           "\">\n<page width=\"200\" height=\"300\">\n<background type=\"solid\" color=\"#ffffffff\" "
           "style=\"plain\"/>\n"
           "<layer>\n" +
           elements + "</layer>\n</page>\n</xournal>\n";
}

std::string stroke(const std::string& attributes, const std::string& width = "2",
                   const std::string& points = "1 1 9 9") {
    return "<stroke tool=\"pen\" color=\"#112233ff\" width=\"" + width + "\" " + attributes + ">" + points +
           "</stroke>\n";
}

struct Loaded {
    xoj::test::TempDir dir;
    std::vector<std::string> messages;
    std::unique_ptr<Document> doc;

    explicit Loaded(const std::string& xml) {
        std::ofstream(dir / "in.xopp", std::ios::binary) << xml;
        doc = LoadHandler(&messages).loadDocument(dir / "in.xopp");
    }

    std::vector<const Element*> elements() const {
        std::vector<const Element*> result;
        for (const Element* e: doc->getPage(0)->getLayersView()[0]->getElementsView()) {
            result.push_back(e);
        }
        return result;
    }

    std::string save() {
        SaveHandler saver;
        saver.prepareSave(doc.get(), dir / "out.xopp");
        saver.saveTo(dir / "out.xopp");
        EXPECT_EQ(saver.getErrorMessage(), "");
        return xoj::test::readXml(dir / "out.xopp");
    }
};

/// The number which the XML of a file says of itself
std::string numberOf(const std::string& xml) {
    for (const auto& tag: xoj::test::tagsOf(xml)) {
        if (tag.name == "xournal") {
            return tag.attributes.at("fileversion");
        }
    }
    return "";
}

}  // namespace

TEST(OddFiles, aStrokeSplitForABadPressureKeepsTheAttributeOnEveryPiece) {
    // Five points, the pressure of the second piece is bad: two strokes come out of one
    Loaded loaded(document(stroke("group=\"g\"", "2 1 -1 1 1", "0 0 10 0 20 0 30 0 40 0")));
    const auto elements = loaded.elements();
    ASSERT_EQ(elements.size(), 2U);
    for (const Element* e: elements) {
        EXPECT_EQ(e->getExtras().get(), (Extras{{"group", "g"}}));
        EXPECT_EQ(uint32_t(e->getColor()), uint32_t(Color(0xff112233U)));
    }
    Loaded again(loaded.save());
    ASSERT_EQ(again.elements().size(), 2U);
    EXPECT_EQ(again.elements()[1]->getExtras().get(), (Extras{{"group", "g"}}));
}

TEST(OddFiles, anUnknownAttributeTwiceTheFirstCountsAndADifferentValueIsSaid) {
    Loaded same(document(stroke("group=\"a\" group=\"a\"")));
    EXPECT_TRUE(same.messages.empty());
    EXPECT_EQ(same.elements().at(0)->getExtras().get(), (Extras{{"group", "a"}}));

    Loaded differing(document(stroke("group=\"a\" group=\"b\"")));
    EXPECT_EQ(differing.messages.size(), 1U);
    EXPECT_EQ(differing.elements().at(0)->getExtras().get(), (Extras{{"group", "a"}}));
    EXPECT_TRUE(differing.doc->getFilepath().empty()) << "Save as";
}

TEST(OddFiles, aKnownAttributeTwiceTheFirstCountsSilently) {
    Loaded loaded(document(stroke("color=\"#ff0000ff\"")));
    EXPECT_TRUE(loaded.messages.empty());
    EXPECT_EQ(uint32_t(loaded.elements().at(0)->getColor()), uint32_t(Color(0xff112233U)));
}

TEST(OddFiles, lineEndsOfWindows) {
    // As after a tool which turns every line end into CR LF, also the one inside of a value
    std::string xml = document(stroke("group=\"a\nb\" kept=\"c&#13;&#10;d\""));
    for (size_t at = 0; (at = xml.find('\n', at)) != std::string::npos; at += 2) {
        xml.insert(at, 1, '\r');
    }
    Loaded loaded(xml);
    EXPECT_TRUE(loaded.messages.empty());
    ASSERT_EQ(loaded.elements().size(), 1U);
    // XML makes one space of a line end in a value, but keeps one written as a reference
    EXPECT_EQ(loaded.elements()[0]->getExtras().get(), (Extras{{"group", "a b"}, {"kept", "c\r\nd"}}));
}

TEST(OddFiles, theNumbersSixSevenAndEight) {
    for (const int number: {6, 7, 8}) {
        SCOPED_TRACE(number);
        Loaded loaded(document(stroke("group=\"g\""), number));
        EXPECT_TRUE(loaded.messages.empty());
        EXPECT_EQ(loaded.elements().at(0)->getExtras().get(), (Extras{{"group", "g"}}));
        const std::string saved = loaded.save();
        EXPECT_NE(saved.find("group=\"g\""), std::string::npos);
        // Present state: an unknown attribute alone does not ask for 8, whatever the file had
        EXPECT_EQ(numberOf(saved), "7");

        Loaded plugin(document(stroke("plugin.p=\"{}\""), number));
        EXPECT_EQ(numberOf(plugin.save()), "8");
    }
}
