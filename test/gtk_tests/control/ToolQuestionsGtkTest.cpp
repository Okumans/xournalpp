/*
 * Xournal++
 *
 * What the window says and does for the tool in use where it depends on which tool it is: the status line, the page of
 * the size/font control, the keys which step a size, the formatting chosen without a text, the link popovers
 *
 * @license GNU GPLv2 or later
 */

#include <cstring>
#include <memory>
#include <string>

#include <adwaita.h>
#include <gdk/gdkkeysyms.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>
#include <pango/pango.h>

#include "../PageViewTestPeer.h"
#include "control/ShapeToolKind.h"
#include "control/ToolHandler.h"
#include "control/canvastool/CanvasToolRegistry.h"
#include "control/toolstyle/ToolController.h"
#include "gui/inputdevices/BareKeyShortcuts.h"
#include "gui/toolbarMenubar/AbstractToolItem.h"
#include "gui/toolbarMenubar/ToolMenuHandler.h"
#include "util/raii/GObjectSPtr.h"

#include "StampTool.h"
#include "ToolFixture.h"

namespace {

using xoj::test::Log;
using xoj::test::STAMP_ID;
using xoj::test::StampTool;

class ToolQuestionsGtk: public ::testing::Test, public ToolFixture {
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

    std::string label(const char* id) { return gtk_label_get_text(GTK_LABEL(window->get(id))); }

    int fontSize() {
        auto* action = G_ACTION(control->getActionDatabase()->getAction(Action::FONT).get());
        xoj::util::GVariantSPtr state(g_action_get_state(action), xoj::util::adopt);
        PangoFontDescription* desc = pango_font_description_from_string(g_variant_get_string(state.get(), nullptr));
        const int size = pango_font_description_get_size(desc);
        pango_font_description_free(desc);
        return size;
    }
};

TEST_F(ToolQuestionsGtk, theStatusLineNamesTheToolInItsSetting) {
    const std::string plain = "Ctrl+K commands · ? shortcuts";
    for (int i = TOOL_PEN; i < TOOL_END_ENTRY; ++i) {
        const auto type = static_cast<ToolType>(i);
        SCOPED_TRACE(toolTypeToString(type));
        choose(type);
        const std::string name = type == TOOL_SHAPE ?
                                         getShapeToolKindSpec(control->getToolHandler()->getShapeKind()).label :
                                         xoj::tool::getToolSpec(type).displayName;
        EXPECT_EQ(label("statusTool"), name);
        EXPECT_EQ(label("statusHint"), type == TOOL_HAND ? "Drag to pan" :
                                       type == TOOL_TEXT ? "Click to start typing" :
                                                           plain);
    }
}

TEST_F(ToolQuestionsGtk, theStatusLineNamesADrawingModeAndAShapeKind) {
    for (ToolType type: {TOOL_PEN, TOOL_HIGHLIGHTER}) {
        choose(type);
        control->getToolController().setToolDrawingType(DRAWING_TYPE_SPLINE);
        EXPECT_EQ(label("statusTool"), "Spline");
        control->getToolController().setToolDrawingType(DRAWING_TYPE_SHAPE_RECOGNIZER);
        EXPECT_EQ(label("statusTool"), "Shape Recognizer");
        control->getToolController().setToolDrawingType(DRAWING_TYPE_DEFAULT);
    }
    control->getToolController().selectShapeTool(ShapeToolKind::Ellipse);
    EXPECT_EQ(label("statusTool"), "Ellipse");
}

TEST_F(ToolQuestionsGtk, theStatusLineNamesAnAddedTool) {
    Log log;
    auto added = control->getToolHandler()->getToolRegistry().add(std::make_unique<StampTool>(log));
    ASSERT_TRUE(added);
    ASSERT_TRUE(control->getToolController().selectTool(STAMP_ID));
    pump();
    EXPECT_EQ(label("statusTool"),
              control->getToolHandler()->activeCanvasTool().spec().displayName);
    EXPECT_EQ(label("statusHint"), "Ctrl+K commands · ? shortcuts");
}

TEST_F(ToolQuestionsGtk, onlyTheTextToolShowsTheFontInPlaceOfTheSizes) {
    AbstractToolItem* item = nullptr;
    for (const auto& i: window->getToolMenuHandler()->getToolItems()) {
        if (i->getId() == "SIZE_OR_FONT") {
            item = i.get();
        }
    }
    ASSERT_NE(item, nullptr);
    auto stack = item->createItem(true);
    for (int i = TOOL_PEN; i < TOOL_END_ENTRY; ++i) {
        const auto type = static_cast<ToolType>(i);
        SCOPED_TRACE(toolTypeToString(type));
        choose(type);
        EXPECT_STREQ(gtk_stack_get_visible_child_name(GTK_STACK(stack.get())), type == TOOL_TEXT ? "font" : "sizes");
    }
    Log log;
    auto added = control->getToolHandler()->getToolRegistry().add(std::make_unique<StampTool>(log));
    ASSERT_TRUE(added);
    choose(TOOL_TEXT);
    ASSERT_TRUE(control->getToolController().selectTool(STAMP_ID));
    pump();
    EXPECT_STREQ(gtk_stack_get_visible_child_name(GTK_STACK(stack.get())), "sizes");
}

TEST_F(ToolQuestionsGtk, theBracketKeysStepTheFontOfTheTextToolAndTheSizeOfOthers) {
    for (ToolType type: {TOOL_TEXT, TOOL_PEN, TOOL_SMART_SELECT, TOOL_LATEX}) {
        SCOPED_TRACE(toolTypeToString(type));
        choose(type);
        const int before = fontSize();
        xoj::keys::handleBareKey(control.get(), GDK_KEY_bracketright, GdkModifierType(0));
        EXPECT_EQ(fontSize() > before, type == TOOL_TEXT);
    }
}

TEST_F(ToolQuestionsGtk, formattingChosenWithoutATextIsKeptByTheTextToolOnly) {
    auto* db = control->getActionDatabase();
    auto* tools = control->getToolHandler();
    choose(TOOL_SMART_SELECT);
    db->fireChangeActionState(Action::TEXT_BOLD, true);
    db->fireChangeActionState(Action::TEXT_ITALIC, true);
    db->fireChangeActionState(Action::TEXT_UNDERLINE, true);
    EXPECT_FALSE(tools->getTextDefaultBold());
    EXPECT_FALSE(tools->getTextDefaultItalic());
    EXPECT_EQ(tools->getTextDefaultAttributes(), 0U);

    choose(TOOL_TEXT);
    db->fireChangeActionState(Action::TEXT_BOLD, true);
    db->fireChangeActionState(Action::TEXT_ITALIC, true);
    db->fireChangeActionState(Action::TEXT_UNDERLINE, true);
    EXPECT_TRUE(tools->getTextDefaultBold());
    EXPECT_TRUE(tools->getTextDefaultItalic());
    EXPECT_NE(tools->getTextDefaultAttributes(), 0U);
}

TEST_F(ToolQuestionsGtk, theLinkPopoversStayOnlyWithTheLinkTool) {
    for (int i = TOOL_PEN; i < TOOL_END_ENTRY; ++i) {
        const auto type = static_cast<ToolType>(i);
        SCOPED_TRACE(toolTypeToString(type));
        choose(TOOL_LINK);
        view->startLink();
        ASSERT_TRUE(PageViewTestPeer::hasLinkHandler(view));
        choose(type);
        control->getToolHandler()->fireToolChanged();
        EXPECT_EQ(PageViewTestPeer::hasLinkHandler(view), type == TOOL_LINK);
    }
}

TEST_F(ToolQuestionsGtk, theKeysOfPenAndHighlighterReturnToFreehand) {
    for (const auto& [key, type]: {std::pair{GDK_KEY_p, TOOL_PEN}, std::pair{GDK_KEY_h, TOOL_HIGHLIGHTER}}) {
        choose(type);
        control->getToolController().setToolDrawingType(DRAWING_TYPE_SPLINE);
        xoj::keys::handleBareKey(control.get(), key, GdkModifierType(0));
        EXPECT_EQ(control->getToolHandler()->getDrawingType(), DRAWING_TYPE_DEFAULT);
    }
}

}  // namespace
