/*
 * Xournal++
 *
 * What the three formats write for an element of every kind with all its properties, byte for byte. The files of
 * test/files/element-formats are the expected XML; a change of one of them is a change of the file format.
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <memory>
#include <regex>
#include <sstream>
#include <string>

#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "control/xojfile/LegacyXoppExportHandler.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/XojPage.h"
#include "util/OutputStream.h"

#include "AllElementKinds.h"
#include "DocumentEdit.h"
#include "TempDir.h"
#include "filesystem.h"

namespace {

struct StringOutput: OutputStream {
    std::string data;
    using OutputStream::write;
    void write(const char* d, size_t n) override { data.append(d, n); }
    void close() override {}
};

std::unique_ptr<Document> everything(const fs::path& recording) {
    auto doc = std::make_unique<Document>(nullptr);
    auto first = std::make_shared<XojPage>(595.0, 842.0);
    auto second = std::make_shared<XojPage>(595.0, 842.0);
    xoj::test::AllKindsOptions options;
    options.page = second->getId();
    options.recording = AudioAttachment::fromFile(u8"take.ogg", recording);
    auto* layer = first->getSelectedLayer();
    for (auto& e: xoj::test::allElementKinds(options)) {
        layer->addElement(xoj::test::writeTo(*layer), std::move(e));
    }
    doc->addPage(xoj::test::writeTo(*doc), first);
    doc->addPage(xoj::test::writeTo(*doc), second);
    return doc;
}

/// Without what differs between machines and runs: the version of the program, the path of the temporary copy of a
/// recording ("/tmp/..." or "C:/...")
std::string comparable(std::string xml) {
    xml = std::regex_replace(xml, std::regex("creator=\"[^\"]*\""), "creator=\"\"");
    xml = std::regex_replace(xml, std::regex("fn=\"(/|[A-Za-z]:)[^\"]*\""), "fn=\"(temporary copy)\"");
    return xml;
}

/// A .xoj holds pictures made anew as PNG. Their bytes depend on the libraries: only that there is one is compared
std::string withoutPictureBytes(const std::string& xml) {
    return std::regex_replace(xml, std::regex("(<image [^>]*>)[A-Za-z0-9+/=\n]+(</image>)"), "$1(picture)$2");
}

/// An export for an older version writes the label of a shape as a text of its own. How high it stands depends on the
/// fonts of the machine
std::string withoutLabelHeights(const std::string& xml) {
    return std::regex_replace(xml, std::regex("(<text [^>]*x=\"[^\"]*\") y=\"[^\"]*\"([^>]* wrap=)"), "$1 y=\"\"$2");
}

/// A version without a matrix shows a turned text upright, at the corner of the box around it. Where that is depends
/// on the fonts of the machine too (TurnedElementFileTest compares it with the box)
std::string withoutCornersOfTurnedTexts(const std::string& xml) {
    return std::regex_replace(xml,
                              std::regex("(<text [^>]*) x=\"[^\"]*\" y=\"[^\"]*\"( matrix=\"(?!\\S+ 0 ))"),
                              "$1 x=\"\" y=\"\"$2");
}

/// The first line which is not the same, of both
std::string firstDifference(const std::string& actual, const std::string& expected) {
    std::istringstream a(actual);
    std::istringstream e(expected);
    std::string lineA;
    std::string lineE;
    for (int n = 1;; n++) {
        const bool moreA = static_cast<bool>(std::getline(a, lineA));
        const bool moreE = static_cast<bool>(std::getline(e, lineE));
        if (!moreA && !moreE) {
            return "only the end of the last line";
        }
        if (moreA != moreE || lineA != lineE) {
            // Quoted: a "\r" at the end of a line can be seen
            return "line " + std::to_string(n) + "\n  written:  " + (moreA ? testing::PrintToString(lineA) : "(none)") +
                   "\n  expected: " + (moreE ? testing::PrintToString(lineE) : "(none)");
        }
    }
}

void expectGolden(const std::string& actual, const char* name) {
    const fs::path file = fs::path(GET_TESTFILE(u8"element-formats")) / name;
    std::ifstream in(file, std::ios::binary);
    std::stringstream expected;
    expected << in.rdbuf();
    const std::string got = withoutCornersOfTurnedTexts(withoutLabelHeights(actual));
    const std::string wanted = withoutCornersOfTurnedTexts(withoutLabelHeights(expected.str()));
    if (got != wanted) {
        const fs::path copy = fs::path(PROJECT_BINARY_DIR) / (std::string("xoj-golden-") + name);
        std::ofstream(copy, std::ios::binary) << actual;
        ADD_FAILURE() << "differs from " << file << ", written to " << copy << ": " << firstDifference(got, wanted);
    }
}

template <class Handler>
std::string written(const Document& doc, const fs::path& target) {
    Handler handler;
    handler.prepareSave(&doc, target);
    StringOutput out;
    handler.saveTo(&out);
    EXPECT_EQ(handler.getErrorMessage(), "");
    return comparable(out.data);
}

class ElementFormatGolden: public ::testing::Test {
protected:
    void SetUp() override {
        std::ofstream(tmp.path() / "take.ogg", std::ios::binary) << "not really a recording";
        doc = everything(tmp.path() / "take.ogg");
    }
    xoj::test::TempDir tmp;
    std::unique_ptr<Document> doc;
};

}  // namespace

TEST_F(ElementFormatGolden, xopp) { expectGolden(written<SaveHandler>(*doc, tmp.path() / "a.xopp"), "current.xml"); }

TEST_F(ElementFormatGolden, xoppForOlderVersions) {
    expectGolden(written<LegacyXoppExportHandler>(*doc, tmp.path() / "a.xopp"), "legacy.xml");
}

TEST_F(ElementFormatGolden, xoj) {
    expectGolden(withoutPictureBytes(written<XojExportHandler>(*doc, tmp.path() / "a.xoj")), "xoj.xml");
}
