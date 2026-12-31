/*
 * Xournal++
 *
 * The style bar of a plugin's tool: its color and its width, and what becomes of them. Whether the preferences offer
 * the tool for a button of the pen
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "../gui/ButtonRows.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/settings/ButtonConfig.h"
#include "control/stylebar/StyleBarController.h"
#include "control/stylebar/StyleBarModel.h"
#include "control/toolstyle/ToolController.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/stylebar/StyleBar.h"
#include "gui/widgets/XournalWidget.h"

#include "LuaApiFixture.h"

#ifdef ENABLE_PLUGINS

namespace {
using xoj::stylebar::ContextKind;
using xoj::stylebar::StyleBarState;
using xoj::stylebar::StyleEdit;
using xoj::stylebar::StyleGroup;
using Lines = std::vector<std::string>;
using Groups = std::vector<StyleGroup>;

constexpr const char* TOOL = "test.box";
constexpr const char* BOTH = "color = 0x1a5fb4, widths = {0.5, 1, 1.5, 2.5, 5},";

/// A tool which reports its color and its width, and leaves a line at the release
std::string script(const std::string& options) {
    return R"lua(
tool = xoj.tools.add{ id = "box", label = "Box", )lua" +
           options + R"lua(
  press = function(e) report(e.color and string.format("%06x", e.color), e.lineWidth) end,
  release = function(e)
    xoj.document.edit("Box", function()
      e.layer:insert{kind = "shape", shape = "rectangle", x = e.x, y = e.y, width = 10, height = 10}
    end)
  end }
)lua";
}

GtkWidget* findWidget(GtkWidget* root, const std::function<bool(GtkWidget*)>& matches) {
    if (matches(root)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findWidget(c, matches)) {
            return found;
        }
    }
    return nullptr;
}

class LuaToolStyleBarGtk: public LuaApiTest {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        LuaApiTest::SetUp();
    }
    void TearDown() override {
        if (control) {
            LuaApiTest::TearDown();
        }
    }

    TestPlugin& add(const std::string& options) {
        TestPlugin& p = load(script(options));
        EXPECT_TRUE(p.valid()) << p.loadProblem();
        return p;
    }
    void chooseTool() {
        ASSERT_TRUE(control->getToolController().selectTool(TOOL));
        pump();
    }

    StyleBarState state() const { return control->getStyleBarController()->state(); }
    std::optional<uint32_t> shownColor() const {
        const auto color = state().color;
        return color ? std::optional(static_cast<uint32_t>(*color) & 0xffffffU) : std::nullopt;
    }
    /// The groups which the bar shows
    Groups shown() const {
        Groups groups;
        for (size_t i = 0; i < xoj::stylebar::STYLE_GROUP_COUNT; ++i) {
            const auto group = static_cast<StyleGroup>(i);
            if (gtk_widget_get_visible(bar().groupWidget(group))) {
                groups.push_back(group);
            }
        }
        return groups;
    }
    bool barIsThere() const {
        GtkWidget* revealer = gtk_widget_get_ancestor(bar().moreButton(), GTK_TYPE_REVEALER);
        return revealer && gtk_revealer_get_reveal_child(GTK_REVEALER(revealer));
    }
    xoj::stylebar::StyleBar& bar() const { return *window->getStyleBar(); }

    /// The five sizes in the bar, thinnest first
    std::vector<GtkToggleButton*> sizes() const {
        std::vector<GtkToggleButton*> buttons;
        findWidget(bar().groupWidget(StyleGroup::Width), [&](GtkWidget* w) {
            if (GTK_IS_TOGGLE_BUTTON(w) && !GTK_IS_MENU_BUTTON(gtk_widget_get_parent(w))) {
                buttons.push_back(GTK_TOGGLE_BUTTON(w));
            }
            return false;
        });
        return buttons;
    }
    GtkMenuButton* colorButton() const {
        return GTK_MENU_BUTTON(findWidget(bar().groupWidget(StyleGroup::Stroke),
                                          [](GtkWidget* w) { return GTK_IS_MENU_BUTTON(w) != 0; }));
    }
    /// Clicks the n-th color of the open popover, and returns it
    std::string pickSwatch(int n) {
        GtkWidget* popover = GTK_WIDGET(gtk_menu_button_get_popover(colorButton()));
        GtkWidget* swatch = findWidget(popover, [n](GtkWidget* w) mutable {
            return gtk_widget_has_css_class(w, "style-bar-swatch") && n-- == 0;
        });
        EXPECT_NE(swatch, nullptr);
        const auto color = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(swatch), "xoj-swatch-color")) & 0xffffffU;
        g_signal_emit_by_name(swatch, "clicked");
        pump();
        char text[8];
        g_snprintf(text, sizeof(text), "%06x", color);
        return text;
    }

    void click(double x = 100, double y = 100) {
        view->onButtonPressEvent(pos(x, y));
        view->onButtonReleaseEvent(pos(x, y));
        pump();
    }

    void sendPen(InputEventType type, guint button) {
        auto* input = GTK_XOURNAL(xournal->getWidget())->input;
        auto* seat = gdk_display_get_default_seat(gtk_widget_get_display(xournal->getWidget()));
        const auto origin = view->getPixelPosition();
        InputEvent e{};
        e.type = type;
        e.device = gdk_seat_get_pointer(seat);
        e.deviceId = DeviceId(e.device);
        e.timestamp = time += 50;
        e.relative = {static_cast<double>(origin.x) + 100, static_cast<double>(origin.y) + 100};
        e.absolute = e.relative;
        e.button = button;
        e.pressure = Point::NO_PRESSURE;
        e.deviceName = "test device";
        e.deviceClass = INPUT_DEVICE_PEN;
        input->dispatchStylusEventForTest(e);
        pump();
    }

    guint32 time = 1000;
};

TEST_F(LuaToolStyleBarGtk, aToolWithoutColorAndWidthHasNoBar) {
    add("");
    control->getToolController().selectTool("xournalpp.pen");
    pump();
    EXPECT_TRUE(barIsThere());
    chooseTool();
    EXPECT_EQ(state().kind, ContextKind::Hidden);
    EXPECT_FALSE(barIsThere());
}

TEST_F(LuaToolStyleBarGtk, itsColorAndItsWidthAreInTheBar) {
    TestPlugin& plugin = add(BOTH);
    chooseTool();
    ASSERT_TRUE(barIsThere());
    EXPECT_EQ(shown(), (Groups{StyleGroup::Stroke, StyleGroup::Width}));
    EXPECT_TRUE(state().colorOnlyLabel) << "it is called Color: a tool may use it for anything";
    ASSERT_EQ(sizes().size(), 5U);
    EXPECT_TRUE(gtk_toggle_button_get_active(sizes()[2]));
    click();
    EXPECT_EQ(plugin.output().back(), "1a5fb4 1.5");

    gtk_toggle_button_set_active(sizes()[4], true);
    pump();
    click();
    EXPECT_EQ(plugin.output().back(), "1a5fb4 5.0");
    gtk_menu_button_popup(colorButton());
    pump();
    const std::string color = pickSwatch(3);
    ASSERT_NE(color, "1a5fb4");
    click();
    EXPECT_EQ(plugin.output().back(), color + " 5.0");

    // From elsewhere, such as the palette and the commands for the sizes
    control->getToolHandler()->setSize(TOOL_SIZE_VERY_FINE);
    control->getToolHandler()->setColor(Color(0x33d17aU), false);
    pump();
    EXPECT_TRUE(gtk_toggle_button_get_active(sizes()[0]));
    EXPECT_EQ(shownColor(), 0x33d17aU);
}

TEST_F(LuaToolStyleBarGtk, aToolWithOneOfThemShowsThatOne) {
    TestPlugin& plugin = add("color = 0x1a5fb4,");
    chooseTool();
    EXPECT_TRUE(barIsThere());
    EXPECT_EQ(shown(), Groups{StyleGroup::Stroke});
    control->getStyleBarController()->apply(StyleEdit{.toolSize = TOOL_SIZE_THICK});
    click();
    EXPECT_EQ(plugin.output().back(), "1a5fb4 nil");
    plugins.clear();

    TestPlugin& other = add("widths = {0.5, 1, 1.5, 2.5, 5},");
    chooseTool();
    EXPECT_TRUE(barIsThere());
    EXPECT_EQ(shown(), Groups{StyleGroup::Width});
    control->getStyleBarController()->apply(StyleEdit{.color = Colors::red, .toolSize = TOOL_SIZE_THICK});
    click();
    EXPECT_EQ(other.output().back(), "nil 2.5");
}

TEST_F(LuaToolStyleBarGtk, theyAreThereAgainAfterAReloadAndARestart) {
    add(BOTH);
    chooseTool();
    control->getStyleBarController()->apply(StyleEdit{.color = Color(0x33d17aU), .toolSize = TOOL_SIZE_THICK});
    const auto expectChosen = [this](const char* when) {
        SCOPED_TRACE(when);
        chooseTool();
        EXPECT_EQ(shown(), (Groups{StyleGroup::Stroke, StyleGroup::Width}));
        EXPECT_TRUE(gtk_toggle_button_get_active(sizes()[3]));
        TestPlugin& plugin = *plugins.back();
        click();
        EXPECT_EQ(plugin.output().back(), "33d17a 2.5");
    };
    expectChosen("at first");

    // With an open popover: it goes with its tool
    gtk_menu_button_popup(colorButton());
    pump();
    GtkWidget* popover = GTK_WIDGET(gtk_menu_button_get_popover(colorButton()));
    ASSERT_TRUE(gtk_widget_get_visible(popover));
    plugins.clear();
    pump();
    EXPECT_FALSE(gtk_widget_get_visible(popover));
    add(BOTH);
    expectChosen("after a reload");

    control->getToolHandler()->saveState();
    SElement saved = control->getSettings()->getCustomElement("tools");
    LuaApiTest::TearDown();
    ToolFixture::setUp([&](Settings& settings) { settings.getCustomElement("tools") = saved; });
    add(BOTH);
    expectChosen("after a restart");
}

TEST_F(LuaToolStyleBarGtk, undoAndRedoLeaveAnOpenPopoverAndTheValues) {
    add(BOTH);
    chooseTool();
    const auto elements = [this] { return page->getSelectedLayer()->getElementsView().size(); };
    const size_t before = elements();
    click();
    ASSERT_EQ(elements(), before + 1);
    gtk_menu_button_popup(colorButton());
    pump();
    GtkWidget* popover = GTK_WIDGET(gtk_menu_button_get_popover(colorButton()));
    ASSERT_TRUE(gtk_widget_get_visible(popover));

    UndoRedoController::undo(control.get());
    pump();
    EXPECT_EQ(elements(), before);
    EXPECT_TRUE(gtk_widget_get_visible(popover));
    UndoRedoController::redo(control.get());
    pump();
    EXPECT_EQ(elements(), before + 1);
    EXPECT_TRUE(gtk_widget_get_visible(popover));
    EXPECT_EQ(shownColor(), 0x1a5fb4U);
    EXPECT_EQ(state().toolSize, TOOL_SIZE_MEDIUM);
}

TEST_F(LuaToolStyleBarGtk, aButtonOfThePenUsesTheWidthAndLeavesTheBarOfTheChosenTool) {
    TestPlugin& plugin = add(BOTH);
    chooseTool();
    control->getStyleBarController()->apply(StyleEdit{.color = Color(0x33d17aU), .toolSize = TOOL_SIZE_THICK});
    ASSERT_TRUE(control->getToolController().selectTool("xournalpp.pen"));
    pump();
    const Groups ofThePen = shown();
    ASSERT_NE(ofThePen, (Groups{StyleGroup::Stroke, StyleGroup::Width}));
    control->getSettings()->getButtonConfig(BUTTON_STYLUS_ONE)->setTool(TOOL, "Box");
    control->getToolHandler()->loadButtonSettings();

    sendPen(BUTTON_PRESS_EVENT, 2);
    sendPen(BUTTON_PRESS_EVENT, 1);
    EXPECT_EQ(control->getToolHandler()->activeCanvasTool().id(), TOOL);
    EXPECT_EQ(shown(), ofThePen);
    sendPen(BUTTON_RELEASE_EVENT, 1);
    sendPen(BUTTON_RELEASE_EVENT, 2);
    EXPECT_EQ(shown(), ofThePen);
    ASSERT_FALSE(plugin.output().empty());
    // As for every tool: by default a button has neither a color nor a size of its own, those of the tool are used
    EXPECT_EQ(plugin.output().back(), "33d17a 2.5");
}

Lines offered(ButtonRows& rows) {
    Lines names;
    for (const auto& [name, icon]: rows.entries()) {
        names.push_back(name);
    }
    return names;
}
bool has(const Lines& names, const std::string& name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

TEST_F(LuaToolStyleBarGtk, aButtonCanHaveTheToolUnlessTheScriptSaysNo) {
    add("");
    {
        ButtonRows rows(paths, *control);
        EXPECT_TRUE(has(offered(rows), "Box"));
    }
    plugins.clear();
    add("deviceButtons = true,");
    {
        ButtonRows rows(paths, *control);
        EXPECT_TRUE(has(offered(rows), "Box"));
    }
    plugins.clear();
    add("deviceButtons = false,");
    ButtonRows rows(paths, *control);
    EXPECT_FALSE(has(offered(rows), "Box"));
}

TEST_F(LuaToolStyleBarGtk, aButtonWhichHasTheToolKeepsIt) {
    auto* config = control->getSettings()->getButtonConfig(BUTTON_STYLUS_ONE);
    config->setTool(TOOL, "Box");
    TestPlugin& plugin = add("deviceButtons = false,");
    {
        ButtonRows rows(paths, *control);
        EXPECT_EQ(rows.chosen(), "Box");
        EXPECT_TRUE(has(offered(rows), "Box"));
    }
    control->getToolHandler()->loadButtonSettings();
    sendPen(BUTTON_PRESS_EVENT, 2);
    sendPen(BUTTON_PRESS_EVENT, 1);
    sendPen(BUTTON_RELEASE_EVENT, 1);
    sendPen(BUTTON_RELEASE_EVENT, 2);
    EXPECT_EQ(plugin.output(), Lines{"nil nil"}) << "it still works";
}

TEST_F(LuaToolStyleBarGtk, deviceButtonsIsTrueOrFalse) {
    TestPlugin& plugin = load(R"lua(
local ok, message = pcall(xoj.tools.add, {id = "box", label = "Box", press = function() end, deviceButtons = "pen"})
report(ok, message)
)lua");
    ASSERT_EQ(plugin.output().size(), 1U);
    EXPECT_EQ(plugin.output()[0].substr(0, 5), "false");
    EXPECT_NE(plugin.output()[0].find("\"deviceButtons\" must be"), std::string::npos) << plugin.output()[0];
}

}  // namespace

#endif
