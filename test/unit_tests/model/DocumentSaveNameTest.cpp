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
