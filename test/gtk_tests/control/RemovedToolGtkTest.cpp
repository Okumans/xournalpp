/*
 * Xournal++
 *
 * A tool which goes away at run time: while it draws, while it is in use, while a button or the preferences name it,
 * and what is left of it when it comes back
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <optional>
#include <string>

#include <adwaita.h>

#include "control/ToolHandler.h"
#include "control/canvastool/CanvasToolRegistry.h"
#include "control/canvastool/ToolCommands.h"
#include "control/commands/CommandRegistry.h"
#include "control/settings/ButtonConfig.h"
#include "control/toolstyle/ToolController.h"
#include "gui/dialog/ButtonConfigGui.h"
#include "undo/UndoRedoHandler.h"

#include "StampTool.h"
#include "ToolFixture.h"

namespace {
using xoj::test::Log;
using xoj::test::STAMP_ID;
using xoj::test::StampTool;

constexpr const char* OTHER_ID = "test.other";

class RemovedToolGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    ToolHandler& tools() { return *control->getToolHandler(); }

    xoj::util::Registration add(const char* id = STAMP_ID, const char* name = "Stamp",
                                InputHandler::Persistence kept = InputHandler::Persistence::NONE) {
        auto added = tools().getToolRegistry().add(std::make_unique<StampTool>(log, id, name, kept));
        EXPECT_TRUE(added);
        return added ? std::move(*added) : xoj::util::Registration();
    }

    void choose(const char* id) {
        ASSERT_TRUE(control->getToolController().selectTool(id));
        pump();
    }

    std::string inUse() { return tools().activeCanvasTool().id(); }

    void setButton(Button button, const std::string& id, const std::string& name = "Stamp") {
        auto* config = control->getSettings()->getButtonConfig(button);
        config->setTool(id, name);
        config->initButton(&tools(), button);
    }

    bool hasCommand(const std::string& id) {
        return control->getCommands().find(xoj::canvastool::ToolCommands::commandId(id)) != nullptr;
    }

    void drag() {
        view->onButtonPressEvent(pos(100, 100));
        view->onMotionNotifyEvent(pos(200, 160));
    }

    Log log;
};

TEST_F(RemovedToolGtk, whileItDraws) {
    auto stamp = add();
    choose(STAMP_ID);
    const size_t before = elementCount();
    drag();

    stamp.reset();
    pump();

    EXPECT_EQ(log, (Log{"press", "move", "cancel"}));
    EXPECT_EQ(elementCount(), before);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    EXPECT_EQ(inUse(), "xournalpp.smartSelect") << "the preferences name no other default tool";
    // The rest of the input sequence goes nowhere
    view->onMotionNotifyEvent(pos(250, 200));
    view->onButtonReleaseEvent(pos(250, 200));
    EXPECT_EQ(log, (Log{"press", "move", "cancel"}));
    EXPECT_EQ(elementCount(), before);
    EXPECT_FALSE(control->getToolController().selectTool(STAMP_ID));
}

TEST_F(RemovedToolGtk, aPreviewWhichStayedAfterTheRelease) {
    auto stamp = add(STAMP_ID, "Stamp", InputHandler::Persistence::LINGERING);
    choose(STAMP_ID);
    drag();
    view->onButtonReleaseEvent(pos(200, 160));
    // A button's tool over it keeps the preview: the removed tool is not the one in use then
    setButton(BUTTON_STYLUS_ONE, "xournalpp.pen", "");
    ASSERT_TRUE(tools().pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));
    ASSERT_EQ(log, (Log{"press", "move", "release"}));

    stamp.reset();
    pump();

    EXPECT_EQ(log, (Log{"press", "move", "release", "cancel"}));
    EXPECT_EQ(inUse(), "xournalpp.pen");
}

TEST_F(RemovedToolGtk, thePreferencesDefaultToolIsChosenInstead) {
    *control->getSettings()->getButtonConfig(BUTTON_DEFAULT) =
            ButtonConfig(TOOL_HIGHLIGHTER, std::nullopt, TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_NONE);
    auto stamp = add();
    choose(STAMP_ID);
    stamp.reset();
    EXPECT_EQ(inUse(), "xournalpp.highlighter");
}

TEST_F(RemovedToolGtk, itWasThePreferencesDefaultTool) {
    auto stamp = add();
    control->getSettings()->getButtonConfig(BUTTON_DEFAULT)->setTool(STAMP_ID, "Stamp");
    control->getSettings()->getButtonConfig(BUTTON_TOUCH)->setTool(STAMP_ID, "Stamp");
    choose(STAMP_ID);
    stamp.reset();
    EXPECT_EQ(inUse(), "xournalpp.smartSelect");
    EXPECT_EQ(control->getSettings()->getButtonConfig(BUTTON_DEFAULT)->getToolId(), STAMP_ID);
    EXPECT_EQ(control->getSettings()->getButtonConfig(BUTTON_TOUCH)->getToolId(), STAMP_ID);
}

TEST_F(RemovedToolGtk, whileAButtonsToolIsInUseOverIt) {
    auto stamp = add();
    choose(STAMP_ID);
    setButton(BUTTON_STYLUS_ONE, "xournalpp.pen", "");
    ASSERT_TRUE(tools().pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));

    stamp.reset();

    EXPECT_EQ(inUse(), "xournalpp.pen") << "the button is still held";
    EXPECT_TRUE(tools().pointActiveToolToToolbarTool());
    EXPECT_EQ(inUse(), "xournalpp.smartSelect");
}

TEST_F(RemovedToolGtk, onAButtonWhichIsHeld) {
    auto stamp = add();
    choose("xournalpp.pen");
    setButton(BUTTON_STYLUS_ONE, STAMP_ID);
    ASSERT_TRUE(tools().hasButtonTool(BUTTON_STYLUS_ONE));
    ASSERT_TRUE(tools().pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));
    drag();

    stamp.reset();

    EXPECT_EQ(log, (Log{"press", "move", "cancel"}));
    EXPECT_EQ(inUse(), "xournalpp.pen");
    EXPECT_FALSE(tools().hasButtonTool(BUTTON_STYLUS_ONE));
    EXPECT_EQ(control->getSettings()->getButtonConfig(BUTTON_STYLUS_ONE)->getToolId(), STAMP_ID) << "it is kept";
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());

    stamp = add();
    EXPECT_TRUE(tools().hasButtonTool(BUTTON_STYLUS_ONE)) << "and works again";
    ASSERT_TRUE(tools().pointActiveToolToButtonTool(BUTTON_STYLUS_ONE));
    EXPECT_EQ(inUse(), STAMP_ID);
}

TEST_F(RemovedToolGtk, itsSettingsAreThereWhenItComesBack) {
    auto stamp = add();
    choose(STAMP_ID);
    tools().setSize(TOOL_SIZE_VERY_THICK);
    tools().setColor(Color(0xff00ff00U), false);
    stamp.reset();
    stamp = add();
    EXPECT_NE(inUse(), STAMP_ID) << "coming back does not take the tool in use";
    choose(STAMP_ID);
    EXPECT_EQ(tools().getSize(), TOOL_SIZE_VERY_THICK);
    EXPECT_EQ(tools().getColor(), Color(0xff00ff00U));
}

TEST_F(RemovedToolGtk, twoToolsAndTheLastOne) {
    const size_t builtins = tools().getToolRegistry().getTools().size();
    auto stamp = add();
    auto other = add(OTHER_ID, "Other");
    choose(STAMP_ID);
    tools().setSize(TOOL_SIZE_VERY_THICK);
    choose(OTHER_ID);
    EXPECT_NE(tools().getSize(), TOOL_SIZE_VERY_THICK) << "each has its own settings";

    stamp.reset();
    EXPECT_EQ(inUse(), OTHER_ID);
    EXPECT_FALSE(hasCommand(STAMP_ID));
    EXPECT_TRUE(hasCommand(OTHER_ID));

    other.reset();
    EXPECT_EQ(inUse(), "xournalpp.smartSelect");
    EXPECT_EQ(tools().getToolRegistry().getTools().size(), builtins);
}

TEST_F(RemovedToolGtk, itHasACommandWhileItIsThere) {
    auto stamp = add();
    const std::string id = xoj::canvastool::ToolCommands::commandId(STAMP_ID);
    const auto* command = control->getCommands().find(id);
    ASSERT_NE(command, nullptr);
    EXPECT_EQ(command->spec.label, "Stamp");
    EXPECT_EQ(command->spec.toolbarName, xoj::canvastool::ToolCommands::toolbarName(STAMP_ID));
    EXPECT_FALSE(command->spec.checked.value_or(true));

    EXPECT_TRUE(control->getCommands().run(id));
    pump();
    EXPECT_EQ(inUse(), STAMP_ID);
    EXPECT_TRUE(control->getCommands().find(id)->spec.checked.value_or(false));
    choose("xournalpp.pen");
    EXPECT_FALSE(control->getCommands().find(id)->spec.checked.value_or(true));

    stamp.reset();
    EXPECT_EQ(control->getCommands().find(id), nullptr);
}

TEST_F(RemovedToolGtk, theRegistrationOutlivesTheApplication) {
    auto stamp = add();
    choose(STAMP_ID);
    tearDown();
    stamp.reset();
}

/// The row of a button in the preferences
TEST_F(RemovedToolGtk, thePreferencesSayThatAButtonsToolIsNotThere) {
    auto stamp = add();
    setButton(BUTTON_STYLUS_ONE, STAMP_ID);
    xoj::util::GObjectSPtr<GtkWidget> group(adw_preferences_group_new(), xoj::util::refsink);
    ButtonConfigGui gui(&paths, group.get(), control->getSettings(), tools().getToolRegistry(), BUTTON_STYLUS_ONE,
                        false, "Stylus");
    auto find = [](GtkWidget* root, auto&& self) -> GtkWidget* {
        if (ADW_IS_EXPANDER_ROW(root)) {
            return root;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
            if (GtkWidget* found = self(c, self)) {
                return found;
            }
        }
        return nullptr;
    };
    GtkWidget* row = find(group.get(), find);
    ASSERT_NE(row, nullptr);
    auto shown = [row] { return std::string(adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(row))); };
    EXPECT_EQ(shown(), "Stamp");

    stamp.reset();
    EXPECT_EQ(shown(), "Stamp (not available)");
    gui.saveSettings();
    const auto* config = control->getSettings()->getButtonConfig(BUTTON_STYLUS_ONE);
    EXPECT_EQ(config->getToolId(), STAMP_ID) << "saving the preferences changes nothing";

    stamp = add();
    EXPECT_EQ(shown(), "Stamp");
}

/// The name comes from a plugin, and rows take their texts for markup unless they are told not to
TEST_F(RemovedToolGtk, thePreferencesShowAnyNameOfATool) {
    const char* name = "Pens & <Rulers>";
    auto stamp = add(STAMP_ID, name);
    setButton(BUTTON_STYLUS_ONE, STAMP_ID, name);
    xoj::util::GObjectSPtr<GtkWidget> group(adw_preferences_group_new(), xoj::util::refsink);
    ButtonConfigGui gui(&paths, group.get(), control->getSettings(), tools().getToolRegistry(), BUTTON_STYLUS_ONE,
                        false, "Stylus");
    auto shows = [name](GtkWidget* root, auto&& self) -> bool {
        if (GTK_IS_LABEL(root) && gtk_widget_has_css_class(root, "subtitle") &&
            std::string(gtk_label_get_text(GTK_LABEL(root))) == name) {
            return true;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
            if (self(c, self)) {
                return true;
            }
        }
        return false;
    };
    EXPECT_TRUE(shows(group.get(), shows));
}

}  // namespace
