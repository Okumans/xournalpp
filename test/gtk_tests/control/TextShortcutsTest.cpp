/*
 * Xournal++
 *
 * The "Text editing" group of the shortcut sheet against a real text editor: every listed key does what its row says.
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../TextEditorTestPeer.h"
#include "control/Control.h"
#include "control/files/DocumentOpener.h"
#include "control/settings/Settings.h"
#include "control/tools/TextEditor.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/ShortcutSheet.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/menus/menubar/Menubar.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Text.h"

namespace {
void pump() {
    while (g_main_context_iteration(nullptr, false)) {}
}

/// The key event of the key caps of a sheet row, as InputContext would build it.
KeyEvent keyEventOf(const std::vector<std::string>& caps) {
    const std::map<std::string, guint> named = {{"+", GDK_KEY_plus},        {"-", GDK_KEY_minus},
                                                {".", GDK_KEY_period},      {",", GDK_KEY_comma},
                                                {"Delete", GDK_KEY_Delete}, {"Backspace", GDK_KEY_BackSpace}};
    KeyEvent e{};
    guint state = 0;
    for (const auto& cap: caps) {
        if (cap == "Ctrl") {
            state |= GDK_CONTROL_MASK;
        } else if (cap == "Shift") {
            state |= GDK_SHIFT_MASK;
        } else if (auto it = named.find(cap); it != named.end()) {
            e.keyval = it->second;
        } else {
            e.keyval = gdk_unicode_to_keyval(g_unichar_tolower(g_utf8_get_char(cap.c_str())));
        }
    }
    if (state & GDK_SHIFT_MASK) {
        e.keyval = gdk_keyval_to_upper(e.keyval);
    }
    e.state = static_cast<GdkModifierType>(state);
    return e;
}

std::string content(const TextEditor& te) {
    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_bounds(TextEditorTestPeer::buffer(&te), &start, &end);
    g_autofree gchar* text = gtk_text_buffer_get_text(TextEditorTestPeer::buffer(&te), &start, &end, true);
    return text;
}

std::string selection(const TextEditor& te) {
    GtkTextIter start;
    GtkTextIter end;
    if (!gtk_text_buffer_get_selection_bounds(TextEditorTestPeer::buffer(&te), &start, &end)) {
        return {};
    }
    g_autofree gchar* text = gtk_text_buffer_get_text(TextEditorTestPeer::buffer(&te), &start, &end, true);
    return text;
}

void cursorToStart(TextEditor& te) {
    GtkTextIter start;
    gtk_text_buffer_get_start_iter(TextEditorTestPeer::buffer(&te), &start);
    gtk_text_buffer_place_cursor(TextEditorTestPeer::buffer(&te), &start);
}

struct Command {
    std::function<void(TextEditor&)> prepare;
    std::function<void(TextEditor&)> verify;
};

void selectAll(TextEditor& te) { te.selectAtCursor(TextEditor::SelectType::ALL); }
void atStart(TextEditor& te) { cursorToStart(te); }
void atEnd(TextEditor& te) { TextEditorTestPeer::moveCursorToEnd(&te); }

std::function<void(TextEditor&)> hasAttribute(Text::InlineAttribute a) {
    return [a](TextEditor& te) { EXPECT_TRUE(te.isCurrentAttribute(a)); };
}
std::function<void(TextEditor&)> leaves(const char* text) {
    return [text](TextEditor& te) { EXPECT_EQ(content(te), text); };
}

/// What each row of the sheet promises, keyed by its description.
std::map<std::string, Command> commands(double size) {
    return {
            {"Bold", {selectAll, [](TextEditor& te) { EXPECT_TRUE(te.isCurrentBold()); }}},
            {"Italic", {selectAll, [](TextEditor& te) { EXPECT_TRUE(te.isCurrentItalic()); }}},
            {"Underline", {selectAll, hasAttribute(Text::UNDERLINE)}},
            {"Strikethrough", {selectAll, hasAttribute(Text::STRIKETHROUGH)}},
            {"Superscript", {selectAll, hasAttribute(Text::SUPERSCRIPT)}},
            {"Subscript", {selectAll, hasAttribute(Text::SUBSCRIPT)}},
            {"Highlight", {selectAll, [](TextEditor& te) { EXPECT_TRUE(te.isCurrentHighlighted()); }}},
            {"Add or change a link", {selectAll, [](TextEditor& te) { EXPECT_TRUE(te.getWordsToLink()); }}},
            {"Larger font", {selectAll, [size](TextEditor& te) { EXPECT_GT(te.getCurrentFont().getSize(), size); }}},
            {"Smaller font", {selectAll, [size](TextEditor& te) { EXPECT_LT(te.getCurrentFont().getSize(), size); }}},
            {"Select all", {atStart, [](TextEditor& te) { EXPECT_EQ(selection(te), "one two three"); }}},
            {"Delete the word before the cursor", {atEnd, leaves("one two ")}},
            {"Delete the word after the cursor", {atStart, leaves(" two three")}},
            {"Delete to the start of the paragraph", {atEnd, leaves("")}},
            {"Delete to the end of the paragraph", {atStart, leaves("")}},
    };
}

GtkWidget* findDescendant(GtkWidget* root, const std::function<bool(GtkWidget*)>& match) {
    if (match(root)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findDescendant(c, match)) {
            return found;
        }
    }
    return nullptr;
}
}  // namespace

class TextShortcutsGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.TextShortcutsGtkTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        pump();
    }

    void TearDown() override {
        window.reset();
        pump();
        control.reset();
        if (app) {
            g_object_unref(app);
            app = nullptr;
        }
        pump();
    }

    std::vector<ShortcutRow> textRows() {
        for (auto& group: collectShortcutGroups(app, window->getMenubar()->getModel())) {
            if (group.title == "Text editing") {
                return group.rows;
            }
        }
        return {};
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

TEST_F(TextShortcutsGtkTest, everyListedKeyDoesWhatItsRowSaysInATextEditor) {
    const auto rows = textRows();
    std::map<std::string, int> listed;
    for (const auto& row: rows) {
        ++listed[row.description];
    }
    for (const auto& [description, command]: commands(0)) {
        EXPECT_EQ(listed[description], 1) << description;
    }
    ASSERT_EQ(rows.size(), commands(0).size());

    double y = 40;
    for (const auto& row: rows) {
        SCOPED_TRACE(row.description);
        // Its own place on the page: at the same one the editor would reopen the previous row's text
        TextEditor te(control.get(), control->getCurrentPage(), window->getXournal()->getWidget(), 100, y += 40);
        TextEditorTestPeer::commitString(&te, "one two three");
        const auto all = commands(te.getCurrentFont().getSize());
        const auto it = all.find(row.description);
        ASSERT_NE(it, all.end());
        it->second.prepare(te);
        EXPECT_TRUE(te.onKeyPressEvent(keyEventOf(row.keys)));
        it->second.verify(te);
    }
}

TEST_F(TextShortcutsGtkTest, theSearchOfTheSheetFindsBold) {
    g_action_group_activate_action(G_ACTION_GROUP(window->getWindow()), "show-shortcuts", nullptr);
    pump();
    GtkWidget* sheet = findDescendant(GTK_WIDGET(window->getWindow()), [](GtkWidget* w) {
        return GTK_IS_POPOVER(w) && gtk_widget_has_css_class(w, "shortcut-sheet");
    });
    ASSERT_NE(sheet, nullptr);
    GtkWidget* entry = findDescendant(sheet, [](GtkWidget* w) { return GTK_IS_SEARCH_ENTRY(w) != 0; });
    ASSERT_NE(entry, nullptr);
    gtk_editable_set_text(GTK_EDITABLE(entry), "bold");
    g_signal_emit_by_name(entry, "search-changed");
    pump();
    EXPECT_NE(findDescendant(sheet,
                             [](GtkWidget* w) {
                                 // Visible up to the popover: the row and its group survived the filter
                                 if (!GTK_IS_LABEL(w) || std::string(gtk_label_get_text(GTK_LABEL(w))) != "Bold") {
                                     return false;
                                 }
                                 for (GtkWidget* p = w; p && !GTK_IS_POPOVER(p); p = gtk_widget_get_parent(p)) {
                                     if (!gtk_widget_get_visible(p)) {
                                         return false;
                                     }
                                 }
                                 return true;
                             }),
              nullptr);
}

// Every column of the sheet is as wide as its widest group: neither a long key combination nor large text must leave a
// single column in a window that has room for two
TEST_F(TextShortcutsGtkTest, theSheetOfAWideWindowKeepsTwoColumns) {
    GtkSettings* settings = gtk_settings_get_default();
    int dpi = 0;
    g_object_get(settings, "gtk-xft-dpi", &dpi, nullptr);
    gtk_window_set_default_size(GTK_WINDOW(window->getWindow()), 1280, 860);
    for (int i = 0; i < 100 && gtk_widget_get_width(GTK_WIDGET(window->getWindow())) < 1000; ++i) {
        g_usleep(10000);
        pump();
    }
    ASSERT_GE(gtk_widget_get_width(GTK_WIDGET(window->getWindow())), 1000);

    // Text somewhat larger than the default (other fonts, longer translations), and much larger
    for (const int textDpi: {104, 128}) {
        SCOPED_TRACE(textDpi);
        g_object_set(settings, "gtk-xft-dpi", textDpi * 1024, nullptr);
        g_action_group_activate_action(G_ACTION_GROUP(window->getWindow()), "show-shortcuts", nullptr);
        GtkWidget* flow = findDescendant(GTK_WIDGET(window->getWindow()), [](GtkWidget* w) {
            return GTK_IS_FLOW_BOX(w) && gtk_widget_get_ancestor(w, GTK_TYPE_POPOVER);
        });
        ASSERT_NE(flow, nullptr);
        // The popover is laid out over the next frames, and until then keeps the layout of its last opening
        const auto columnCount = [flow]() {
            std::set<int> columns;
            for (GtkWidget* c = gtk_widget_get_first_child(flow); c; c = gtk_widget_get_next_sibling(c)) {
                graphene_rect_t bounds;
                if (gtk_widget_get_width(c) > 0 && gtk_widget_compute_bounds(c, flow, &bounds)) {
                    columns.insert(static_cast<int>(bounds.origin.x));
                }
            }
            return columns.size();
        };
        for (int i = 0; i < 200 && columnCount() < 2; ++i) {
            g_usleep(10000);
            pump();
        }
        EXPECT_GE(columnCount(), 2U);
        gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(flow, GTK_TYPE_POPOVER)));
        pump();
    }
    g_object_set(settings, "gtk-xft-dpi", dpi, nullptr);
}
