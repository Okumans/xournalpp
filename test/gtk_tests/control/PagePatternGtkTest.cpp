/*
 * Xournal++
 *
 * The page patterns as the menu and a plugin see them
 *
 * @license GNU GPLv2 or later
 */

#include <regex>
#include <string>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/pagetype/PageTypeHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/GladeSearchpath.h"
#include "model/PageType.h"
#include "util/OutputStream.h"

#include "../plugin/InstalledPluginFixture.h"
#include "../plugin/LuaApiFixture.h"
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

/// The name under which a page of this type is saved, and its config
std::string saved(const PageType& type) {
    Document doc(nullptr);
    auto page = std::make_shared<XojPage>(100.0, 100.0);
    page->setBackgroundType(xoj::test::writeTo(*page), type);
    doc.addPage(xoj::test::writeTo(doc), page);
    SaveHandler handler;
    handler.prepareSave(&doc, "unused.xopp");
    StringOutput out;
    handler.saveTo(&out);
    std::smatch match;
    std::regex_search(out.data, match, std::regex("style=\"([^\"]*)\"(?: config=\"([^\"]*)\")?"));
    return match[1].str() + (match[2].length() ? " " + match[2].str() : "");
}

std::vector<std::string> entries(PageTypeHandler& types) {
    std::vector<std::string> res;
    for (const auto& info: types.getPageTypes()) {
        res.push_back(info->name + " = " + saved(info->page));
    }
    return res;
}

class PagePatternGtkTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override { ToolFixture::setUp(); }
    void TearDown() override { ToolFixture::tearDown(); }
};

TEST_F(PagePatternGtkTest, theMenuHasTheEntriesOfTheShippedFile) {
    EXPECT_EQ(entries(*control->getPageTypes()),
              (std::vector<std::string>{
                      "Plain = plain", "Ruled = ruled", "Ruled with vertical line = lined",
                      "Ruled with vertical line on the right = lined m1=-72", "Staves = staves", "Graph = graph",
                      "Dotted = dotted", "Isometric Dotted = isodotted", "Isometric Graph = isograph",
                      "Graph with border = graph m1=40,rm=1",
                      "Graph with border (bold every 5th) = graph m1=20,rm=1,bli=5,blw=1"}));
    const auto& special = control->getPageTypes()->getSpecialPageTypes();
    ASSERT_EQ(special.size(), 2U);
    EXPECT_EQ(special[0]->name, "With PDF background");
    EXPECT_TRUE(special[0]->page.isPdfPage());
    EXPECT_EQ(special[1]->name, "Image");
    EXPECT_TRUE(special[1]->page.isImagePage());
}

TEST_F(PagePatternGtkTest, withoutTheFileTheMenuHasTheEightPatterns) {
    const xoj::test::TempDir empty;
    GladeSearchpath nothing;
    nothing.addSearchDirectory(empty.path());
    PageTypeHandler types(&nothing);
    destroyMessageDialogs();
    pump();

    EXPECT_EQ(entries(types),
              (std::vector<std::string>{"Plain = plain", "Ruled = ruled", "Ruled with vertical line = lined",
                                        "Staves = staves", "Graph = graph", "Dotted = dotted",
                                        "Isometric Dotted = isodotted", "Isometric Graph = isograph"}));
}

#ifdef ENABLE_PLUGINS

class PagePatternLuaGtkTest: public LuaApiTest {};

TEST_F(PagePatternLuaGtkTest, theFunctionsTakeAndGiveTheNames) {
    EXPECT_EQ(run(R"(
        local function now()
            local page = app.getDocumentStructure().pages[1]
            return page.pageTypeFormat .. ' ' .. page.pageTypeConfig
        end
        for _, name in ipairs{ "plain", "ruled", "lined", "staves", "graph", "dotted", "isodotted", "isograph",
                               "nosuch", ":copy" } do
            app.changeCurrentPageBackground(name, "r1=20")
            report(name, now())
        end
        for _, name in ipairs{ "plain", "ruled", "lined", "staves", "graph", "dotted", "isodotted", "isograph",
                               "pdf", ":pdf", "image", ":copy", "nosuch" } do
            local ok = pcall(xoj.document.edit, "paper", function() xoj.document.currentPage().background = name end)
            report(name, ok, xoj.document.currentPage().background)
        end
    )"),
              (std::vector<std::string>{"plain plain r1=20",     "ruled ruled r1=20",
                                        "lined lined r1=20",     "staves staves r1=20",
                                        "graph graph r1=20",     "dotted dotted r1=20",
                                        "isodotted isodotted r1=20", "isograph isograph r1=20",
                                        "nosuch plain r1=20",    ":copy plain r1=20",
                                        "plain true plain",      "ruled true ruled",
                                        "lined true lined",      "staves true staves",
                                        "graph true graph",      "dotted true dotted",
                                        "isodotted true isodotted", "isograph true isograph",
                                        "pdf false isograph",    ":pdf false isograph",
                                        "image false isograph",  ":copy false isograph",
                                        "nosuch false isograph"}));
}

#endif

}  // namespace
