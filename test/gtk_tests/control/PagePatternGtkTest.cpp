/*
 * Xournal++
 *
 * The page patterns as the menu and a plugin see them
 *
 * @license GNU GPLv2 or later
 */

#include <optional>
#include <regex>
#include <string>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../plugin/InstalledPluginFixture.h"
#include "../plugin/LuaApiFixture.h"
#include "control/pagetype/PageTypeHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/menus/MenuIndex.h"
#include "gui/menus/popoverMenus/PageTypeSelectionPopover.h"
#include "model/PageType.h"
#include "util/OutputStream.h"

#include "DocumentEdit.h"
#include "HexDotsPattern.h"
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
              (std::vector<std::string>{"Plain = plain", "Ruled = ruled", "Ruled with vertical line = lined",
                                        "Ruled with vertical line on the right = lined m1=-72", "Staves = staves",
                                        "Graph = graph", "Dotted = dotted", "Isometric Dotted = isodotted",
                                        "Isometric Graph = isograph", "Graph with border = graph m1=40,rm=1",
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
    EXPECT_EQ(
            run(R"(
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
            (std::vector<std::string>{"plain plain r1=20",         "ruled ruled r1=20",        "lined lined r1=20",
                                      "staves staves r1=20",       "graph graph r1=20",        "dotted dotted r1=20",
                                      "isodotted isodotted r1=20", "isograph isograph r1=20",  "nosuch plain r1=20",
                                      ":copy plain r1=20",         "plain true plain",         "ruled true ruled",
                                      "lined true lined",          "staves true staves",       "graph true graph",
                                      "dotted true dotted",        "isodotted true isodotted", "isograph true isograph",
                                      "pdf false isograph",        ":pdf false isograph",      "image false isograph",
                                      ":copy false isograph",      "nosuch false isograph"}));
}

/// The pattern of the tests is registered before the window is made, as one of a plugin loaded at start would be
class NinthPatternGtkTest: public LuaApiTest {
protected:
    void SetUp() override {
        registration = xoj::test::registerHexDots();
        ASSERT_TRUE(registration);
        LuaApiTest::SetUp();
    }
    std::optional<xoj::util::Registration> registration;
};

TEST_F(NinthPatternGtkTest, isOfferedInTheMenuAndSetFromLua) {
    const auto& types = control->getPageTypes()->getPageTypes();
    ASSERT_FALSE(types.empty());
    EXPECT_EQ(types.back()->name, "Hexagon dots");
    EXPECT_EQ(saved(types.back()->page), "hexdots");

    g_action_group_activate_action(G_ACTION_GROUP(control->getGtkWindow()), "menu.pick-page-type",
                                   PageTypeSelectionMenuBase::targetOf(types.back()->page));
    pump();
    EXPECT_EQ(control->getCurrentPage()->getBackgroundType().id, "hexdots");

    EXPECT_EQ(run(R"(
        app.changeCurrentPageBackground("plain")
        app.changeCurrentPageBackground("hexdots", "r1=30")
        local page = app.getDocumentStructure().pages[1]
        report(page.pageTypeFormat, page.pageTypeConfig)
        xoj.document.edit("paper", function() xoj.document.currentPage().background = "plain" end)
        xoj.document.edit("paper", function() xoj.document.currentPage().background = "hexdots" end)
        report(xoj.document.currentPage().background)
    )"),
              (std::vector<std::string>{"hexdots r1=30", "hexdots"}));
}

#endif

/// Counts how often a page is said to have changed
struct ChangedPages: DocumentListener {
    void pageChanged(size_t page) override { pages.push_back(page); }
    void documentChanged(DocumentChangeType) override {}
    std::vector<size_t> pages;
};

/// The entry of the "Paper Background" menu with this label
std::optional<xoj::menu::MenuCommand> paperEntry(Control& control, const std::string& label) {
    for (auto& command: xoj::menu::collectMenuCommands(control.getWindow()->getMenuModel())) {
        if (command.action == "win.menu.pick-page-type" && command.label == label) {
            return std::move(command);
        }
    }
    return std::nullopt;
}

/// The button of a popover of page types whose preview has this name
GtkWidget* previewNamed(GtkWidget* widget, const std::string& name) {
    if (GTK_IS_TOGGLE_BUTTON(widget)) {
        GtkWidget* child = gtk_button_get_child(GTK_BUTTON(widget));
        const char* tooltip = child ? gtk_widget_get_tooltip_text(child) : nullptr;
        if (tooltip && name == tooltip) {
            return widget;
        }
    }
    for (GtkWidget* c = gtk_widget_get_first_child(widget); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = previewNamed(c, name)) {
            return found;
        }
    }
    return nullptr;
}

TEST_F(PagePatternGtkTest, aPatternWhichComesAndGoesIsInTheMenusAtOnce) {
    PageTypeSelectionPopover selection(control.get(), control->getSettings(),
                                       GTK_APPLICATION_WINDOW(control->getWindow()->getWindow()));
    xoj::util::WidgetSPtr popover(GTK_WIDGET(g_object_ref_sink(selection.createPopover())), xoj::util::adopt);
    ASSERT_FALSE(paperEntry(*control, "Hexagon dots"));
    ASSERT_FALSE(previewNamed(popover.get(), "Hexagon dots"));

    auto registration = xoj::test::registerHexDots();
    ASSERT_TRUE(registration);
    const auto entry = paperEntry(*control, "Hexagon dots");
    ASSERT_TRUE(entry) << "the menu bar";
    GtkWidget* preview = previewNamed(popover.get(), "Hexagon dots");
    ASSERT_TRUE(preview) << "the popover for new pages, which was made before";

    g_action_group_activate_action(G_ACTION_GROUP(control->getGtkWindow()), "menu.pick-page-type", entry->target.get());
    pump();
    EXPECT_EQ(control->getCurrentPage()->getBackgroundType().id, "hexdots");

    GVariant* target = gtk_actionable_get_action_target_value(GTK_ACTIONABLE(preview));
    g_action_group_activate_action(G_ACTION_GROUP(control->getGtkWindow()), "select-page-type-of-new-page", target);
    pump();
    xoj::util::GVariantSPtr state(
            g_action_group_get_action_state(G_ACTION_GROUP(control->getGtkWindow()), "select-page-type-of-new-page"),
            xoj::util::adopt);
    EXPECT_TRUE(g_variant_equal(state.get(), target));

    registration.reset();
    EXPECT_FALSE(paperEntry(*control, "Hexagon dots"));
    EXPECT_FALSE(previewNamed(popover.get(), "Hexagon dots"));
    // What was chosen for new pages is kept: a page of it is plain until the pattern is back
    registration = xoj::test::registerHexDots();
    EXPECT_TRUE(paperEntry(*control, "Hexagon dots"));
}

TEST_F(PagePatternGtkTest, anOpenPageIsDrawnAnewWhenItsPatternComes) {
    control->getCurrentPage()->setBackgroundType(xoj::test::writeTo(*control->getCurrentPage()),
                                                 PageType(xoj::test::HexDotsPattern::ID));
    ChangedPages changed;
    changed.registerListener(control.get());
    auto registration = xoj::test::registerHexDots();
    EXPECT_EQ(changed.pages, std::vector<size_t>{0});
    registration.reset();
    EXPECT_EQ(changed.pages, (std::vector<size_t>{0, 0}));
    changed.unregisterListener();
}

}  // namespace
