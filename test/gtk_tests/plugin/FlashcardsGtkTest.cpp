/*
 * Xournal++
 *
 * The shipped plugin Flashcards
 *
 * @license GNU GPLv2 or later
 */

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

#include "model/Text.h"
#include "undo/ElementSteps.h"

#include "model/PluginData.h"

#include "BlocksDriver.h"
#include "RealInput.h"

#ifdef ENABLE_PLUGINS

namespace {

std::string contentOf(const fs::path& file) {
    std::ifstream in(fs::path(PROJECT_SOURCE_DIR) / file);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

class FlashcardsTest: public PluginBlocks {
protected:
    /// As the text tool does
    void writeText(const std::string& words) {
        auto text = std::make_unique<Text>();
        text->setText(words);
        text->move(60, 60 + 40 * ++written);
        const PageRef on = control->getDocument()->getPage(0);
        xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), on, *on->getSelectedLayer(),
                                std::move(text));
        settle();
    }
    void start() {
        addPlugin("Flashcards", contentOf("plugins/Flashcards/main.lua"), "api=2\npermissions=\n");
        startWindow();
        openPanel("Flashcards.cards");
    }
    /// The plugin reads the cards when it starts: switched on again, it reads those which were written meanwhile
    void readAgain() {
        plugins().reload("Flashcards");
        settle();
        openPanel("Flashcards.cards");
    }
    std::string textOfBlock(const std::string& key) const {
        GtkWidget* w = block(key);
        if (!w) {
            return "(no block)";
        }
        GtkWidget* found = findWidget(w, [](GtkWidget* c) { return GTK_IS_LABEL(c) && gtk_widget_get_mapped(c); });
        return found ? gtk_label_get_text(GTK_LABEL(found)) : "(no text)";
    }
    void press(const std::string& key) {
        GtkWidget* w = block(key);
        ASSERT_TRUE(w) << key;
        letButtonsAge();
        g_signal_emit_by_name(w, "clicked");
        settle();
    }
    /// Of the texts in their order, -1 if a text has none
    std::vector<int> known() const {
        std::vector<int> found;
        for (const auto& e: control->getDocument()->getPage(0)->getSelectedLayer()->getElements()) {
            const std::string* data = xoj::PluginData("Flashcards").find(e->getExtras());
            const size_t at = data ? data->rfind(':') : std::string::npos;
            found.push_back(at == std::string::npos ? -1 : std::stoi(data->substr(at + 1)));
        }
        return found;
    }
    int written = 0;
};

TEST_F(FlashcardsTest, asksEachCardAndRatesIt) {
    start();
    writeText("Capital of Peru :: Lima");
    writeText("Not a card");
    writeText("Plant sugar ::  Photosynthesis ");
    writeText("No back ::");
    readAgain();
    EXPECT_EQ(textOfBlock("progress progress"), "Card 1 of 2");
    EXPECT_EQ(textOfBlock("label front"), "Capital of Peru");
    EXPECT_FALSE(block("label back"));
    press("button open");
    EXPECT_EQ(textOfBlock("label back"), "Lima");
    press("button good");
    EXPECT_EQ(textOfBlock("progress progress"), "Card 2 of 2");
    EXPECT_EQ(textOfBlock("label front"), "Plant sugar");
    press("button open");
    EXPECT_EQ(textOfBlock("label back"), "Photosynthesis");
    press("button bad");
    EXPECT_TRUE(text("Done for today"));
    EXPECT_EQ(control->getUndoRedoHandler()->undoDescription(), "Undo: Rate card");

    // Those which were known less often come first
    press("button again");
    EXPECT_EQ(textOfBlock("label front"), "Plant sugar");
    EXPECT_EQ(textOfBlock("progress progress"), "Card 1 of 2");
}

TEST_F(FlashcardsTest, theKeysAnswerAndRate) {
    start();
    writeText("Capital of Peru :: Lima");
    writeText("Capital of Chile :: Santiago");
    readAgain();
    ASSERT_TRUE(gtk_widget_grab_focus(block("button open")));
    letButtonsAge();
    key(GDK_KEY_space);
    xoj::test::runMainLoop(400);
    ASSERT_TRUE(block("label back"));
    letButtonsAge();
    key(GDK_KEY_2);
    settle();
    EXPECT_EQ(textOfBlock("label front"), "Capital of Chile");
}

/// The space bar shows the answer, and again it means "Good"
TEST_F(FlashcardsTest, spaceAfterShowAnswerMeansGood) {
    start();
    writeText("Capital of Peru :: Lima");
    writeText("Capital of Chile :: Santiago");
    readAgain();
    ASSERT_TRUE(gtk_widget_grab_focus(block("button open")));
    letButtonsAge();
    key(GDK_KEY_space);
    xoj::test::runMainLoop(400);
    ASSERT_TRUE(block("button good"));
    EXPECT_EQ(gtk_root_get_focus(GTK_ROOT(gtkWindow())), block("button good"));
    letButtonsAge();
    key(GDK_KEY_space);
    xoj::test::runMainLoop(400);
    EXPECT_EQ(textOfBlock("label front"), "Capital of Chile");
    EXPECT_EQ(known(), (std::vector<int>{1, -1}));
}

#ifndef _WIN32
TEST_F(FlashcardsTest, realSpaceWhichIsHeldShowsTheAnswerAndRatesNothing) {
    start();
    writeText("Capital of Peru :: Lima");
    writeText("Capital of Chile :: Santiago");
    readAgain();
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "no X server with XTEST";
    }
    ASSERT_TRUE(gtk_widget_grab_focus(block("button open")));
    letButtonsAge();
    input.hold(0x20, 1500);
    EXPECT_EQ(textOfBlock("label back"), "Lima");
    EXPECT_EQ(known(), (std::vector<int>{-1, -1}));
    EXPECT_EQ(gtk_root_get_focus(GTK_ROOT(gtkWindow())), block("button good"));
    input.tap(0x20);
    EXPECT_EQ(textOfBlock("label front"), "Capital of Chile");
    EXPECT_EQ(known(), (std::vector<int>{1, -1}));
}

/// From the command on, the mouse is not needed
TEST_F(FlashcardsTest, realKeysAloneForARound) {
    start();
    writeText("Capital of Peru :: Lima");
    writeText("Capital of Chile :: Santiago");
    readAgain();
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "no X server with XTEST";
    }
    gtk_root_set_focus(GTK_ROOT(gtkWindow()), nullptr);
    ASSERT_TRUE(control->getCommands().run("panel:Flashcards.cards"));
    settle();
    letButtonsAge();
    ASSERT_EQ(gtk_root_get_focus(GTK_ROOT(gtkWindow())), block("button open"));
    input.tap(0x20);  // Show answer
    input.tap(0x20);  // Good
    EXPECT_EQ(textOfBlock("label front"), "Capital of Chile");
    ASSERT_EQ(gtk_root_get_focus(GTK_ROOT(gtkWindow())), block("button open"));
    input.tap(0x20);
    input.tap('3');  // Easy
    EXPECT_TRUE(text("Done for today"));
    EXPECT_EQ(known(), (std::vector<int>{1, 3}));
    ASSERT_EQ(gtk_root_get_focus(GTK_ROOT(gtkWindow())), block("button again"));
    input.tap(0x20);
    EXPECT_EQ(textOfBlock("progress progress"), "Card 1 of 2");
}
#endif

TEST_F(FlashcardsTest, saysHowToWriteACardIfThereIsNone) {
    start();
    EXPECT_TRUE(text("No cards yet"));
    writeText("Capital of Peru :: Lima");
    press("button again");
    EXPECT_EQ(textOfBlock("label front"), "Capital of Peru");
}

TEST_F(FlashcardsTest, aCardWhichWasDeletedMeanwhileIsPassedOver) {
    start();
    writeText("Capital of Peru :: Lima");
    writeText("Capital of Chile :: Santiago");
    readAgain();
    press("button open");
    control->getUndoRedoHandler()->undo();
    control->getUndoRedoHandler()->undo();
    press("button good");
    EXPECT_TRUE(messageDialogs().empty());
    EXPECT_EQ(textOfBlock("label front"), "Capital of Chile");
}

TEST_F(FlashcardsTest, isShippedSwitchedOff) {
    Plugin plugin(nullptr, "Flashcards", fs::path(PROJECT_SOURCE_DIR) / "plugins" / "Flashcards");
    EXPECT_FALSE(plugin.isDefaultEnabled());
    EXPECT_TRUE(plugin.isValid());
}

}  // namespace

#endif
