/*
 * Xournal++
 *
 * The shipped plugin Headings, and the example "Tasks" of docs/plugins/panels.md
 *
 * @license GNU GPLv2 or later
 */

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

#include "control/PageBackgroundChangeController.h"
#include "control/pages/PageController.h"
#include "model/Text.h"
#include "undo/ElementSteps.h"

#include "PanelDriver.h"

#ifdef ENABLE_PLUGINS

namespace {

std::string contentOf(const fs::path& file) {
    std::ifstream in(fs::path(PROJECT_SOURCE_DIR) / file);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

class HeadingsTest: public PanelTest {
protected:
    void addPage() {
        control->getPageBackgroundChangeController()->insertNewPage(control->getDocument()->getPageCount(), false);
        settle();
    }
    /// As the text tool does
    void writeText(size_t pageNumber, const std::string& words, double y, double size) {
        auto text = std::make_unique<Text>();
        text->setText(words);
        XojFont font = text->getFont();
        font.setSize(size);
        text->setFont(font);
        text->move(60, y);
        const PageRef on = control->getDocument()->getPage(pageNumber);
        xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), on, *on->getSelectedLayer(),
                                std::move(text));
        settle();
    }
};

TEST_F(HeadingsTest, listsTheLargeTextsInTheirOrder) {
    addPlugin("Headings", contentOf("plugins/Headings/main.lua"), "api=2\npermissions=\n");
    startWindow();
    openPanel("Headings.headings");
    EXPECT_TRUE(label("Texts in size 18 or larger are listed here"));

    addPage();
    writeText(1, "Second page", 100, 24);
    writeText(0, "Lower", 300, 18);
    writeText(0, "Upper", 100, 30);
    writeText(0, "Small print", 200, 12);
    EXPECT_EQ(rows(), (Lines{"Upper|1", "Lower|1", "Second page|2"}));

    undo();
    undo();
    EXPECT_EQ(rows(), (Lines{"Lower|1", "Second page|2"}));

    // The numbers follow the pages
    control->getPageController().movePages({1}, 0);
    settle();
    EXPECT_EQ(rows(), (Lines{"Second page|1", "Lower|2"}));
    click("Lower");
    xoj::test::runMainLoop();
    EXPECT_EQ(control->getCurrentPageNo(), 1U);

    // Switched on while the document is open
    plugins().reload("Headings");
    settle();
    openPanel("Headings.headings");
    EXPECT_EQ(rows(), (Lines{"Second page|1", "Lower|2"}));
}

TEST_F(HeadingsTest, isShippedSwitchedOff) {
    Plugin plugin(nullptr, "Headings", fs::path(PROJECT_SOURCE_DIR) / "plugins" / "Headings");
    EXPECT_FALSE(plugin.isDefaultEnabled());
    EXPECT_FALSE(plugin.getPermissions().isUnlisted());
}

TEST_F(HeadingsTest, theTasksOfTheDocumentation) {
    const std::string page = contentOf("docs/plugins/panels.md");
    const std::string begin = "```lua\n";
    const size_t at = page.rfind(begin) + begin.size();
    addPlugin("tasks", page.substr(at, page.find("```", at) - at), "api=2\npermissions=\n");
    startWindow();
    openPanel("tasks.tasks");
    writeText(0, "Buy ink", 100, 12);
    writeText(0, "Write", 200, 12);
    control->selectAllOnPage();
    settle();
    ASSERT_TRUE(button("Make tasks of the selected texts"));
    clickButton("Make tasks of the selected texts");
    EXPECT_EQ(rows(), (Lines{"[ ]|Buy ink|Page 1", "[ ]|Write|Page 1"}));
    clickBox("Buy ink");
    EXPECT_EQ(rows(), (Lines{"[x]|Buy ink|Page 1", "[ ]|Write|Page 1"}));
    undo();
    EXPECT_EQ(rows(), (Lines{"[ ]|Buy ink|Page 1", "[ ]|Write|Page 1"}));
    clickBox("Write");
    clickButton("Remove finished tasks from the list");
    EXPECT_EQ(rows(), Lines{"[ ]|Buy ink|Page 1"});
}

}  // namespace

#endif
