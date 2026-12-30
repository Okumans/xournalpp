/*
 * Xournal++
 *
 * The tabs of the sidebar: which ones are there, in which order, and which one is open
 *
 * @license GNU GPLv2 or later
 */

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <cairo-pdf.h>
#include <cairo.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/pages/PageController.h"
#include "gui/XournalView.h"
#include "gui/sidebar/AbstractSidebarPage.h"
#include "gui/sidebar/SidebarTabs.h"
#include "undo/UndoRedoHandler.h"

#include "SidebarGtkFixture.h"

using namespace xoj::sidebar_test;

namespace {

using Names = std::vector<std::string>;

const std::string CONTENTS = "Contents";
const std::string PAGES = "Page Preview";
const std::string LAYERS = "Layer Preview";
const std::string LAYERSTACK = "Layerstack Preview";

void writePdf(const fs::path& path, size_t pages, bool bookmarks) {
    cairo_surface_t* s = cairo_pdf_surface_create(reinterpret_cast<const char*>(path.u8string().c_str()), 200, 260);
    cairo_t* cr = cairo_create(s);
    for (size_t i = 0; i < pages; ++i) {
        if (bookmarks) {
            const std::string attributes = "page=" + std::to_string(i + 1) + " pos=[0 0]";
            cairo_pdf_surface_add_outline(s, CAIRO_PDF_OUTLINE_ROOT, "Chapter", attributes.c_str(),
                                          static_cast<cairo_pdf_outline_flags_t>(0));
        }
        cairo_rectangle(cr, 20, 20, 60, 60);
        cairo_fill(cr);
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(s);
}

class SidebarTabsGtkTest: public SidebarGtkFixture {
protected:
    void SetUp() override {
        dir = fs::temp_directory_path() / "xopp_gtk_sidebar_tabs";
        fs::remove_all(dir);
        fs::create_directories(dir);
        writePdf(dir / "book.pdf", 3, true);
        writePdf(dir / "other.pdf", 2, true);
        writePdf(dir / "plain.pdf", 2, false);
        SidebarGtkFixture::SetUp();
    }
    void TearDown() override {
        SidebarGtkFixture::TearDown();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    void open(const char* file) {
        const auto done = std::make_shared<bool>(false);  // for a late callback
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(dir / file, false, -1,
                                                                             [done](bool) { *done = true; });
        ASSERT_TRUE(waitFor([done] { return *done; }));
        runMainLoop();  // and what the sidebar and the window do about the new document
    }

    /// As the next start of the program, with the settings of this one
    void restart() {
        control->saveSettings();
        SidebarGtkFixture::TearDown();
        SidebarGtkFixture::SetUp();
    }

    // Everything is read from the widgets: this is what the user has
    /// Of all tabs, in the row or in its menu
    std::vector<GtkWidget*> buttons() const {
        std::vector<GtkWidget*> result;
        for (GtkWidget* w = gtk_widget_get_first_child(window->get("bxSidebarTopActions")); w;
             w = gtk_widget_get_next_sibling(w)) {
            if (GTK_IS_TOGGLE_BUTTON(w) && gtk_widget_get_visible(w)) {
                result.push_back(w);
            }
        }
        return result;
    }
    /// Those in the row, from the start of the line
    Names inRow() const {
        Names names;
        for (GtkWidget* b: buttons()) {
            if (gtk_widget_get_mapped(b)) {
                names.push_back(nameOf(b));
            }
        }
        return names;
    }
    GtkMenuButton* menuButton() const {
        return GTK_MENU_BUTTON(gtk_widget_get_last_child(window->get("bxSidebarTopActions")));
    }
    bool hasMenu() const { return gtk_widget_get_mapped(GTK_WIDGET(menuButton())); }
    GtkPopover* menu() const { return gtk_menu_button_get_popover(menuButton()); }
    bool menuIsOpen() const { return gtk_widget_get_mapped(GTK_WIDGET(menu())); }
    void openMenu() const {
        gtk_menu_button_popup(menuButton());
        ASSERT_TRUE(waitFor([this] { return menuIsOpen(); }));
        runMainLoop();
    }
    std::vector<GtkWidget*> menuRows() const {
        std::vector<GtkWidget*> rows;
        GtkWidget* list = findWidget(GTK_WIDGET(menu()), [](GtkWidget* w) { return GTK_IS_LIST_BOX(w); });
        for (GtkWidget* w = gtk_widget_get_first_child(list); w; w = gtk_widget_get_next_sibling(w)) {
            rows.push_back(w);
        }
        return rows;
    }
    static std::string textOf(GtkWidget* row) {
        return gtk_label_get_text(GTK_LABEL(findWidget(row, [](GtkWidget* w) { return GTK_IS_LABEL(w); })));
    }
    Names menuNames() const {
        Names names;
        for (GtkWidget* row: menuRows()) {
            names.push_back(textOf(row));
        }
        return names;
    }
    /// With the keyboard
    void choose(const std::string& name) const {
        for (GtkWidget* row: menuRows()) {
            if (textOf(row) == name) {
                ASSERT_TRUE(gtk_widget_grab_focus(row));
                gtk_widget_activate(row);
                ASSERT_TRUE(waitFor([this] { return !menuIsOpen(); }));
                runMainLoop();
                return;
            }
        }
        FAIL() << "not in the menu: " << name;
    }
    static std::string nameOf(GtkWidget* button) {
        const char* name = button ? gtk_widget_get_tooltip_text(button) : nullptr;
        return name ? name : "";
    }
    Names tabs() const {
        Names names;
        for (GtkWidget* b: buttons()) {
            names.push_back(nameOf(b));
        }
        return names;
    }
    /// The one whose button is pressed in. Its contents, and nothing else, are visible
    std::string openTab() const {
        std::string name;
        for (GtkWidget* b: buttons()) {
            if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(b))) {
                EXPECT_EQ(name, "") << "two are pressed in";
                name = nameOf(b);
            }
        }
        EXPECT_EQ(contents().size(), name.empty() ? 0u : 1u);
        return name;
    }
    std::vector<GtkWidget*> contents() const {
        std::vector<GtkWidget*> visible;
        for (GtkWidget* w = gtk_widget_get_first_child(window->get("sidebarContents")); w;
             w = gtk_widget_get_next_sibling(w)) {
            if (gtk_widget_get_visible(w)) {
                visible.push_back(w);
            }
        }
        return visible;
    }
    void click(const std::string& name) const {
        for (GtkWidget* b: buttons()) {
            if (nameOf(b) == name) {
                g_signal_emit_by_name(b, "clicked");
                runMainLoop();
                return;
            }
        }
        FAIL() << "no tab " << name;
    }
    bool sensitive(const char* id) const { return gtk_widget_is_sensitive(window->get(id)); }

    fs::path dir;
};

TEST_F(SidebarTabsGtkTest, theOrderAndTheFirstTab) {
    EXPECT_EQ(tabs(), (Names{PAGES, LAYERS, LAYERSTACK}));
    EXPECT_EQ(openTab(), PAGES);
    open("book.pdf");
    EXPECT_EQ(tabs(), (Names{CONTENTS, PAGES, LAYERS, LAYERSTACK}));
    EXPECT_EQ(openTab(), CONTENTS) << "a document with bookmarks opens on them";
    open("plain.pdf");
    EXPECT_EQ(tabs(), (Names{PAGES, LAYERS, LAYERSTACK}));
    EXPECT_EQ(openTab(), PAGES);
}

TEST_F(SidebarTabsGtkTest, aClickOpensATab) {
    open("book.pdf");
    for (const std::string& name: {LAYERSTACK, PAGES, CONTENTS, LAYERS}) {
        click(name);
        EXPECT_EQ(openTab(), name);
        click(name);
        EXPECT_EQ(openTab(), name) << "the open one stays open";
    }
}

TEST_F(SidebarTabsGtkTest, anotherDocumentOpensTheFirstTab) {
    open("plain.pdf");
    click(LAYERS);
    open("plain.pdf");
    EXPECT_EQ(openTab(), PAGES);
    open("book.pdf");
    click(LAYERS);
    open("other.pdf");
    EXPECT_EQ(openTab(), CONTENTS);
}

TEST_F(SidebarTabsGtkTest, anEditOfTheDocumentKeepsTheTab) {
    open("book.pdf");
    click(LAYERS);
    control->getPageController().rotatePages({0}, 90);
    ASSERT_TRUE(control->getUndoRedoHandler()->canUndo());
    runMainLoop();
    EXPECT_EQ(openTab(), LAYERS) << "rotating";
    control->getUndoRedoHandler()->undo();
    runMainLoop();
    EXPECT_EQ(openTab(), LAYERS) << "undoing a rotation";
    ASSERT_EQ(control->getPageController().insertPdfPages(dir / "other.pdf", {0}, 1), "");
    runMainLoop();
    EXPECT_EQ(openTab(), LAYERS) << "inserting PDF pages";
}

TEST_F(SidebarTabsGtkTest, hidingTheSidebarKeepsTheTab) {
    click(LAYERS);
    control->setShowSidebar(false);
    runMainLoop(300);
    control->setShowSidebar(true);
    runMainLoop(300);
    EXPECT_EQ(openTab(), LAYERS);

    control->setShowSidebar(false);
    runMainLoop(300);
    open("book.pdf");
    control->setShowSidebar(true);
    runMainLoop(300);
    EXPECT_EQ(openTab(), CONTENTS);
}

TEST_F(SidebarTabsGtkTest, onTheOtherSideAllIsTheSame) {
    click(LAYERS);
    const Names before = tabs();
    control->getSettings()->setSidebarOnRight(true);
    setWidth(180);
    EXPECT_EQ(openTab(), LAYERS);
    EXPECT_EQ(tabs(), before);
    control->getSettings()->setSidebarOnRight(false);
    setWidth(180);
    EXPECT_EQ(openTab(), LAYERS);
}

TEST_F(SidebarTabsGtkTest, aJobWhichBlocksTheProgramGreysAllTabs) {
    ASSERT_TRUE(sensitive("bxSidebarTopActions"));
    control->block("working");
    EXPECT_FALSE(sensitive("bxSidebarTopActions"));
    EXPECT_FALSE(sensitive("buttonCloseSidebar"));
    size_t count = 0;
    for (GtkWidget* w = gtk_widget_get_first_child(window->get("sidebarContents")); w;
         w = gtk_widget_get_next_sibling(w), ++count) {
        EXPECT_FALSE(gtk_widget_is_sensitive(w));
    }
    EXPECT_EQ(count, 4u);
    EXPECT_EQ(openTab(), PAGES);
    control->unblock("working");
    EXPECT_TRUE(sensitive("bxSidebarTopActions"));
    EXPECT_TRUE(sensitive("buttonCloseSidebar"));
    for (GtkWidget* w = gtk_widget_get_first_child(window->get("sidebarContents")); w;
         w = gtk_widget_get_next_sibling(w)) {
        EXPECT_TRUE(gtk_widget_is_sensitive(w));
    }
}

TEST_F(SidebarTabsGtkTest, aStartOpensTheFirstTab) {
    click(LAYERS);
    restart();
    EXPECT_EQ(openTab(), PAGES);
}

TEST_F(SidebarTabsGtkTest, theBuiltInTabsFitIntoTheDefaultWidth) {
    open("book.pdf");
    setWidth(180);
    EXPECT_EQ(gtk_widget_get_width(window->get("sidebar")), 180);
    GtkWidget* row = window->get("bxSidebarTopActions");
    float end = 0;
    for (GtkWidget* b: buttons()) {
        EXPECT_TRUE(gtk_widget_get_mapped(b)) << nameOf(b);
        const auto bounds = boundsIn(b, row);
        EXPECT_EQ(bounds.size.width, 30) << nameOf(b);
        EXPECT_EQ(bounds.origin.x, end) << nameOf(b);
        end = bounds.origin.x + bounds.size.width + 2;
    }
    EXPECT_EQ(buttons().size(), 4u);
    EXPECT_FALSE(hasMenu());
}

/// A tab as a plugin can have it: it knows nothing of the document
class PanelPage final: public AbstractSidebarPage {
public:
    struct State {
        GtkWidget* entry = nullptr;
        bool enabled = false;
        int alive = 0;
    };
    PanelPage(Control* control, State& state):
            AbstractSidebarPage(control), widget(gtk_entry_new(), xoj::util::refsink), state(state) {
        state.entry = widget.get();
        ++state.alive;
    }
    ~PanelPage() override { --state.alive; }
    void enableSidebar() override { state.enabled = true; }
    void disableSidebar() override { state.enabled = false; }
    void layout() override {}
    bool hasData() override { return true; }
    GtkWidget* getWidget() override { return widget.get(); }

private:
    xoj::util::WidgetSPtr widget;
    State& state;
};

class ChangingTabsGtkTest: public SidebarTabsGtkTest {
protected:
    void TearDown() override {
        added.clear();
        SidebarTabsGtkTest::TearDown();
    }

    /// The tab is there until its entry in `added` is gone
    void addPanel(const std::string& id, CommandPlace place = {}, bool staysOpen = false) {
        added[id] = control->getSidebarTabs().add(
                {id, id, "view-list-symbolic", place,
                 [this, id] { return std::make_unique<PanelPage>(control.get(), states[id]); }, staysOpen});
        ASSERT_TRUE(added[id]);
        runMainLoop();
    }
    /// One more of a built-in tab, with another id
    void addCopy(const std::string& builtIn, const std::string& id) {
        for (const auto& tab: control->getSidebarTabs().getTabs()) {
            if (tab->id == builtIn) {
                SidebarTab copy = *tab;
                copy.id = copy.name = id;
                copy.place = {};
                added[id] = control->getSidebarTabs().add(std::move(copy));
                break;
            }
        }
        ASSERT_TRUE(added[id]);
        runMainLoop();
    }
    void remove(const std::string& id) {
        const PoisonFreedMemory poison;
        added.erase(id);
        runMainLoop();
    }
    /// As a plugin which is on: its panel has its place from the start
    void addPluginPanel(const std::string& id) { addPanel(id, {CommandPlace::LOADING, 0}, true); }
    void addPanels(int count) {
        for (int i = 1; i <= count; ++i) {
            addPanel("panel " + std::to_string(i));
        }
    }
    GtkWidget* focus() const { return gtk_window_get_focus(control->getGtkWindow()); }

    std::map<std::string, PanelPage::State> states;
    std::map<std::string, std::optional<xoj::util::Registration>> added;
};

TEST_F(ChangingTabsGtkTest, aTabComesAndGoes) {
    const Names builtIn = tabs();
    click(LAYERS);
    addPanel("b", {CommandPlace::LOADING, 1});
    addPanel("later");
    addPanel("a", {CommandPlace::LOADING, 0});
    EXPECT_EQ(tabs(), (Names{PAGES, LAYERS, LAYERSTACK, "a", "b", "later"}));
    EXPECT_EQ(openTab(), LAYERS) << "a new one does not open by itself";
    EXPECT_FALSE(states["a"].enabled);

    click("a");
    EXPECT_EQ(openTab(), "a");
    EXPECT_TRUE(states["a"].enabled);
    remove("b");
    EXPECT_EQ(tabs(), (Names{PAGES, LAYERS, LAYERSTACK, "a", "later"}));
    EXPECT_EQ(openTab(), "a") << "another one has gone";
    EXPECT_EQ(states["b"].alive, 0);
    addPanel("b", {CommandPlace::LOADING, 1});
    EXPECT_EQ(tabs(), (Names{PAGES, LAYERS, LAYERSTACK, "a", "b", "later"})) << "its old place";

    remove("later");
    remove("b");
    remove("a");
    EXPECT_EQ(tabs(), builtIn);
    EXPECT_EQ(openTab(), PAGES);
}

TEST_F(ChangingTabsGtkTest, theFirstOneOpensWhenTheOpenOneGoes) {
    open("book.pdf");
    addPanel("a");
    click("a");
    remove("a");
    EXPECT_EQ(openTab(), CONTENTS);
    click(LAYERS);
    EXPECT_EQ(openTab(), LAYERS);

    addPanel("a");
    click("a");
    control->getPageController().rotatePages({0}, 90);
    runMainLoop();
    EXPECT_EQ(openTab(), "a");
    open("plain.pdf");
    EXPECT_EQ(openTab(), PAGES);
}

TEST_F(ChangingTabsGtkTest, theKeyboardGoesToTheCanvasWithTheTab) {
    addPanel("a");
    addPanel("b");
    click("a");
    gtk_widget_grab_focus(states["a"].entry);
    ASSERT_TRUE(focus() && gtk_widget_is_ancestor(focus(), states["a"].entry));
    remove("b");
    ASSERT_TRUE(focus() && gtk_widget_is_ancestor(focus(), states["a"].entry)) << "another one has gone";
    remove("a");
    EXPECT_EQ(focus(), window->getXournal()->getWidget());
}

TEST_F(ChangingTabsGtkTest, aTabWhichComesWhileAJobRunsIsGreyToo) {
    control->block("working");
    addPanel("a");
    EXPECT_FALSE(gtk_widget_is_sensitive(states["a"].entry));
    control->unblock("working");
    EXPECT_TRUE(gtk_widget_is_sensitive(states["a"].entry));
    addPanel("b");
    EXPECT_TRUE(gtk_widget_is_sensitive(states["b"].entry));
}

TEST_F(ChangingTabsGtkTest, tabsChangeWhileTheSidebarIsHidden) {
    control->setShowSidebar(false);
    runMainLoop(300);
    addPanel("a");
    addPanel("b");
    remove("a");
    control->setShowSidebar(true);
    runMainLoop(300);
    EXPECT_EQ(tabs(), (Names{PAGES, LAYERS, LAYERSTACK, "b"}));
    EXPECT_EQ(openTab(), PAGES);
}

TEST_F(ChangingTabsGtkTest, aLateTabKnowsTheDocument) {
    open("book.pdf");
    addCopy(CONTENTS_TAB, "late contents");
    addCopy(PAGES_TAB, "late pages");
    EXPECT_EQ(tabs(), (Names{CONTENTS, PAGES, LAYERS, LAYERSTACK, "late contents", "late pages"}));
    click("late pages");
    EXPECT_NE(card(2), nullptr);
    EXPECT_EQ(card(3), nullptr);
    pressKey(card(1), GDK_KEY_space, GDK_CONTROL_MASK);
    EXPECT_EQ(sidebar()->getSelectedPages(), (std::vector<size_t>{0, 1}))
            << "it has the current page, and is the one which is asked";
    remove("late pages");
    EXPECT_TRUE(sidebar()->getSelectedPages().empty());
    EXPECT_EQ(openTab(), CONTENTS);

    // Whether it has content is asked after it has heard of the document itself
    open("plain.pdf");
    EXPECT_EQ(tabs(), (Names{PAGES, LAYERS, LAYERSTACK}));
    open("book.pdf");
    EXPECT_EQ(tabs(), (Names{CONTENTS, PAGES, LAYERS, LAYERSTACK, "late contents"}));
}

/// The miniatures are drawn by other threads
TEST_F(ChangingTabsGtkTest, aTabGoesWhileItsMiniaturesAreDrawn) {
    makePages(20);
    for (int i = 0; i < 5; ++i) {
        addCopy(PAGES_TAB, "late");
        sidebar()->selectTab("late");
        remove("late");
    }
    EXPECT_EQ(openTab(), PAGES);
}

/// 180 px have room for three buttons and the one of the menu
TEST_F(ChangingTabsGtkTest, whatDoesNotFitIsInTheMenu) {
    setWidth(180);
    addPanels(10);
    EXPECT_EQ(gtk_widget_get_width(window->get("sidebar")), 180) << "the panels do not make it wider";
    EXPECT_EQ(inRow(), (Names{PAGES, LAYERS, LAYERSTACK}));
    ASSERT_TRUE(hasMenu());
    openMenu();
    EXPECT_EQ(menuNames(), (Names{"panel 1", "panel 2", "panel 3", "panel 4", "panel 5", "panel 6", "panel 7",
                                  "panel 8", "panel 9", "panel 10"}));

    for (GtkWidget* row: menuRows()) {
        GtkWidget* label = findWidget(row, [](GtkWidget* w) { return GTK_IS_LABEL(w); });
        EXPECT_FALSE(pango_layout_is_ellipsized(gtk_label_get_layout(GTK_LABEL(label)))) << textOf(row);
    }

    choose("panel 7");
    EXPECT_EQ(openTab(), "panel 7");
    EXPECT_EQ(inRow(), (Names{PAGES, LAYERS, "panel 7"})) << "the open one is always in the row";
    EXPECT_EQ(nameOf(focus()), "panel 7");
    openMenu();
    EXPECT_EQ(menuNames().size(), 10u);
    EXPECT_EQ(menuNames().front(), LAYERSTACK);
    choose(LAYERSTACK);
    EXPECT_EQ(openTab(), LAYERSTACK);

    click(LAYERS);
    EXPECT_EQ(inRow(), (Names{PAGES, LAYERS, LAYERSTACK}));
    setWidth(600);
    EXPECT_EQ(inRow(), tabs());
    EXPECT_FALSE(hasMenu());
    setWidth(180);
    EXPECT_EQ(inRow(), (Names{PAGES, LAYERS, LAYERSTACK}));
    EXPECT_TRUE(hasMenu());
}

/// As on a slow computer while something fades
TEST_F(ChangingTabsGtkTest, theKeyboardComesToTheChosenTabWhileTheProgramOnlyDraws) {
    setWidth(180);
    addPanels(5);
    openMenu();
    const guint drawing = g_idle_add_full(
            GDK_PRIORITY_REDRAW, +[](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr, nullptr);
    choose("panel 5");
    EXPECT_TRUE(waitFor([this] { return nameOf(focus()) == "panel 5"; })) << "it is at " << nameOf(focus());
    g_source_remove(drawing);
}

TEST_F(ChangingTabsGtkTest, theBuiltInTabsGoIntoTheMenuToo) {
    open("book.pdf");
    setWidth(180);
    addPanels(2);
    EXPECT_EQ(inRow(), (Names{CONTENTS, PAGES, LAYERS}));
    sidebar()->selectTab("panel 2");
    runMainLoop();
    EXPECT_EQ(inRow(), (Names{CONTENTS, PAGES, "panel 2"}));
    openMenu();
    EXPECT_EQ(menuNames(), (Names{LAYERS, LAYERSTACK, "panel 1"}));
    choose(LAYERSTACK);
    EXPECT_EQ(openTab(), LAYERSTACK);

    open("plain.pdf");
    openMenu();
    EXPECT_EQ(menuNames(), (Names{"panel 1", "panel 2"})) << "one without content is not in the menu";
}

TEST_F(ChangingTabsGtkTest, theRowFollowsTheDirectionOfTheText) {
    setWidth(180);
    addPanels(3);
    GtkWidget* row = window->get("bxSidebarTopActions");
    gtk_widget_set_direction(row, GTK_TEXT_DIR_RTL);
    runMainLoop();
    float end = static_cast<float>(gtk_widget_get_width(row));
    for (GtkWidget* b: buttons()) {
        if (gtk_widget_get_mapped(b)) {
            const auto bounds = boundsIn(b, row);
            EXPECT_EQ(bounds.origin.x + bounds.size.width, end) << nameOf(b);
            end = bounds.origin.x - 2;
        }
    }
    const auto last = boundsIn(GTK_WIDGET(menuButton()), row);
    EXPECT_EQ(last.origin.x + last.size.width, end);
    EXPECT_GE(last.origin.x, 0);
}

TEST_F(ChangingTabsGtkTest, theOpenMenuFollowsTheTabs) {
    setWidth(180);
    addPanels(4);
    openMenu();
    EXPECT_EQ(menuNames(), (Names{"panel 1", "panel 2", "panel 3", "panel 4"}));
    gtk_widget_grab_focus(menuRows().at(2));
    remove("panel 3");
    EXPECT_EQ(menuNames(), (Names{"panel 1", "panel 2", "panel 4"}));
    sidebar()->selectTab("panel 1");
    runMainLoop();
    EXPECT_EQ(menuNames(), (Names{LAYERSTACK, "panel 2", "panel 4"})) << "the open one has moved into the row";
    addPanel("new");
    EXPECT_EQ(menuNames(), (Names{LAYERSTACK, "panel 2", "panel 4", "new"}));
    EXPECT_TRUE(menuIsOpen());
    for (const char* id: {"new", "panel 2", "panel 4", "panel 1"}) {
        remove(id);
    }
    EXPECT_TRUE(waitFor([this] { return !menuIsOpen(); }));
    EXPECT_FALSE(hasMenu());
    EXPECT_EQ(openTab(), PAGES);
}

TEST_F(ChangingTabsGtkTest, aJobWhichBlocksTheProgramClosesTheMenu) {
    setWidth(180);
    addPanels(4);
    openMenu();
    control->block("working");
    EXPECT_TRUE(waitFor([this] { return !menuIsOpen(); }));
    EXPECT_FALSE(gtk_widget_is_sensitive(GTK_WIDGET(menuButton())));
    control->unblock("working");
    openMenu();
    EXPECT_EQ(menuNames().size(), 4u);
}

TEST_F(ChangingTabsGtkTest, theWindowClosesWithTheMenuOpen) {
    setWidth(180);
    addPanels(4);
    openMenu();
}

TEST_F(ChangingTabsGtkTest, aPanelStaysOpenForAnotherDocument) {
    addPluginPanel("notes");
    click("notes");
    open("book.pdf");
    EXPECT_EQ(openTab(), "notes");
    open("plain.pdf");
    EXPECT_EQ(openTab(), "notes");
    click(LAYERS);
    open("book.pdf");
    EXPECT_EQ(openTab(), CONTENTS) << "the user has left it";
}

TEST_F(ChangingTabsGtkTest, aPanelIsOpenAfterARestart) {
    addPluginPanel("notes");
    click("notes");
    added.clear();
    restart();
    EXPECT_EQ(openTab(), PAGES) << "its plugin is not there";
    open("book.pdf");
    EXPECT_EQ(openTab(), CONTENTS);
    added.clear();
    restart();
    addPluginPanel("notes");
    EXPECT_EQ(openTab(), "notes") << "it was not forgotten, and comes late";
    click(LAYERS);
    added.clear();
    restart();
    addPluginPanel("notes");
    EXPECT_EQ(openTab(), PAGES);
}

TEST_F(ChangingTabsGtkTest, aPanelWhichComesAgainIsOpenAgain) {
    addPluginPanel("notes");
    click("notes");
    remove("notes");
    EXPECT_EQ(openTab(), PAGES);
    addPluginPanel("notes");
    EXPECT_EQ(openTab(), "notes") << "the plugin was loaded again";

    remove("notes");
    click(LAYERS);
    addPluginPanel("notes");
    EXPECT_EQ(openTab(), LAYERS) << "the user has chosen another tab since";
}

TEST_F(ChangingTabsGtkTest, thePanelComesBackAlthoughTheFirstTabIsClicked) {
    addPluginPanel("notes");
    click("notes");
    remove("notes");
    ASSERT_EQ(openTab(), PAGES);
    click(PAGES);
    addPluginPanel("notes");
    EXPECT_EQ(openTab(), "notes") << "a click on the open tab chooses nothing";
}

}  // namespace
