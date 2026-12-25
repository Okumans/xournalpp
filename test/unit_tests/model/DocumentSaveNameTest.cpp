/*
 * Xournal++
 *
 * The suggested name of an export: date placeholders of the template are expanded, the document's name is not
 *
 * @license GNU GPLv2 or later
 */

#include <ctime>
#include <string>

#include <gtest/gtest.h>

#include "model/Document.h"
#include "util/StringUtils.h"

#include "filesystem.h"

namespace {
std::string thisYear() {
    const std::time_t now = std::time(nullptr);
    return std::to_string(1900 + std::localtime(&now)->tm_year);
}
}  // namespace

TEST(DocumentSaveName, namesOfTheDocumentAreNotExpanded) {
    for (const std::string name:
         {"Report%20final", "Budget 50%off", "Q3 %d results", "100% done", "a%3Fb", "a%Fb", "x%%y", "%Y%{date}"}) {
        Document doc(nullptr);
        doc.setFilepath(fs::temp_directory_path() / (name + ".xopp"));
        for (const char* wildcard: {"%{name}", "%{file}"}) {
            const std::string templ = std::string(wildcard) + " %Y";
            const auto suggestion =
                    doc.createSaveFilename(Document::PDF, u8"%F-Note", std::u8string(templ.begin(), templ.end()));
            EXPECT_EQ(std::string(char_cast(suggestion.u8string().c_str())), name + " " + thisYear()) << wildcard;
        }
    }
}

TEST(DocumentSaveName, aDocumentMadeFromAPictureOrTemplateIsNamedAfterIt) {
    const fs::path folder = fs::temp_directory_path() / "somewhere";
    for (const char* source: {"photo.png", "SCAN 1.PNG", "mine.xopt"}) {
        Document doc(nullptr);
        doc.setMadeFrom(folder / source);

        EXPECT_TRUE(doc.getFilepath().empty());
        EXPECT_EQ(doc.createSaveFoldername(fs::temp_directory_path()), folder);
        const auto stem = fs::path(source).stem();
        EXPECT_EQ(doc.createSaveFilename(Document::XOPP, u8"%F-Note", u8"").stem(), stem);
        EXPECT_EQ(doc.createSaveFilename(Document::PDF, u8"%F-Note", u8"%{name}"), stem);

        // Its own name counts as soon as it has one
        doc.setFilepath(folder / "saved.xopp");
        EXPECT_EQ(doc.createSaveFilename(Document::PDF, u8"%F-Note", u8"%{name}"), fs::path("saved"));
    }
}
