/*
 * Xournal++
 *
 * The XML which we write opens by the rules of upstream 1.3.8, see OpenableBy138.h
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/xojfile/LegacyXoppExportHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/XojPage.h"
#include "util/OutputStream.h"

#include "AllElementKinds.h"
#include "DocumentEdit.h"
#include "OpenableBy138.h"
#include "filesystem.h"

namespace {

struct StringOutput: OutputStream {
    std::string data;
    using OutputStream::write;
    void write(const char* d, size_t n) override { data.append(d, n); }
    void close() override {}
};

template <class Handler>
std::string written(const Document& doc) {
    Handler handler;
    handler.prepareSave(&doc, fs::path("readers.xopp"));
    StringOutput out;
    handler.saveTo(&out);
    return out.data;
}

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream content;
    content << in.rdbuf();
    return content.str();
}

}  // namespace

TEST(UpstreamReaders, theCheckFindsAMissingSide) {
    EXPECT_EQ(xoj::test::refusedBy138(R"(<image left="1" top="1" right="2">x</image>)"),
              (std::vector<std::string>{"image: bottom"}));
    EXPECT_EQ(xoj::test::refusedBy138(R"(<stroke tool="pen" width="1">1 1 2 2</stroke>)"),
              (std::vector<std::string>{"stroke: color"}));
    EXPECT_EQ(xoj::test::refusedBy138(R"(<teximage matrix="1 0 0 1 0 0" text="x">x</teximage>)"),
              (std::vector<std::string>{"teximage with matrix"}));
}

/// Every kind, turned ones among them: nothing but the known exception stands in the way
TEST(UpstreamReaders, everyKindOpens) {
    Document doc(nullptr);
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    for (auto& e: xoj::test::allElementKinds()) {
        page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(e));
    }
    doc.addPage(xoj::test::writeTo(doc), page);

    for (const std::string& xml: {written<SaveHandler>(doc), written<LegacyXoppExportHandler>(doc)}) {
        const auto refused = xoj::test::refusedBy138(xml);
        for (const auto& line: refused) {
            EXPECT_TRUE(xoj::test::isKnownRefusal(line)) << line;
        }
        // Present state: the turned text, picture and formula are what fails. Remove with the exception
        EXPECT_FALSE(refused.empty()) << "repaired? Remove the exception in OpenableBy138.h";
    }
}

TEST(UpstreamReaders, theKeptFilesOfPicturesOpen) {
    for (const char* name: {"picture.xopp", "picture-moved.xopp", "picture-stretched.xopp", "picture-upside-down.xopp",
                            "picture-pasted.xopp", "picture-turned.xopp", "picture-mirrored.xopp"}) {
        SCOPED_TRACE(name);
        const std::string xml = read(fs::path(GET_TESTFILE(u8"tests-of-today")) / name);
        ASSERT_FALSE(xml.empty());
        const bool upright = std::string(name) != "picture-turned.xopp" && std::string(name) != "picture-mirrored.xopp";
        EXPECT_EQ(xoj::test::refusedBy138(xml),
                  upright ? std::vector<std::string>{} : std::vector<std::string>{"image with matrix"});
    }
}
