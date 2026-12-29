/*
 * Xournal++
 *
 * The tabs of the sidebar: which ones are there, in which order, and which one is open
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <vector>

#include <cairo-pdf.h>
#include <cairo.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/pages/PageController.h"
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

    // Everything is read from the widgets: this is what the user has
    std::vector<GtkWidget*> buttons() const {
        std::vector<GtkWidget*> result;
        for (GtkWidget* w = gtk_widget_get_first_child(window->get("bxSidebarTopActions")); w;
             w = gtk_widget_get_next_sibling(w)) {
            if (gtk_widget_get_visible(w)) {
                result.push_back(w);
            }
        }
        return result;
    }
    static std::string nameOf(GtkWidget* button) { return gtk_widget_get_tooltip_text(button); }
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

}  // namespace
