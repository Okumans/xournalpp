/*
 * Xournal++
 *
 * A LaTeX render is only accepted for the text it was made from, and only for the document it was started in.
 * The LaTeX command is a shell script which waits until the test lets it finish.
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <functional>
#include <memory>
#include <string>

#include <glib.h>

#include "control/LatexController.h"
#include "control/UndoRedoController.h"
#include "control/files/DocumentOpener.h"
#include "control/settings/ButtonConfig.h"
#include "control/settings/LatexSettings.h"
#include "control/toolstyle/StyleController.h"  // for StyleController
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "model/TexImage.h"
#include "undo/UndoRedoHandler.h"

#include "DocumentEdit.h"
#include "ToolFixture.h"
#include "WaitFor.h"

#ifndef G_OS_WIN32
namespace {
/// As xoj::test::waitFor, with the time which running LaTeX or an export may take on a busy machine
bool waitFor(const std::function<bool()>& condition) { return xoj::test::waitFor(condition, 20); }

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

/// The first widget of an open window which matches
GtkWidget* findInWindows(const std::function<bool(GtkWidget*)>& matches) {
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWidget*>(g_list_model_get_item(windows, i));
        g_object_unref(w);
        if (GtkWidget* found = gtk_widget_get_visible(w) ? findWidget(w, matches) : nullptr) {
            return found;
        }
    }
    return nullptr;
}

GtkWidget* findButton(const char* label) {
    return findInWindows([label](GtkWidget* w) {
        return GTK_IS_BUTTON(w) && g_strcmp0(gtk_button_get_label(GTK_BUTTON(w)), label) == 0;
    });
}

void makePdf(const fs::path& path, double width) {
    cairo_surface_t* s = cairo_pdf_surface_create(path.string().c_str(), width, 20);
    cairo_t* cr = cairo_create(s);
    cairo_move_to(cr, 1, 15);
    cairo_show_text(cr, "x");
    cairo_destroy(cr);
    cairo_surface_destroy(s);
}

double widthOf(const TexImage& tex) { return tex.getPdf()->getSize().width; }

class LatexRender: public ToolFixture, public ::testing::Test {
protected:
    void SetUp() override {
        ToolFixture::setUp();
        gchar* tmp = g_dir_make_tmp("xoj-latex-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);

        // The first render is 100 pt wide, the second one 300 pt. Each waits for its gate file.
        makePdf(dir / "0.pdf", 100);
        makePdf(dir / "1.pdf", 300);
        script(dir / "gen.sh", "cd_dir='" + dir.string() +
                                       "'\n"
                                       "n=$(cat \"$cd_dir/count\" 2>/dev/null || echo 0)\n"
                                       "echo $((n+1)) > \"$cd_dir/count\"\n"
                                       "while [ ! -e \"$cd_dir/gate$n\" ] && [ -d \"$cd_dir\" ]; do sleep 0.02; done\n"
                                       "cp \"$cd_dir/$n.pdf\" tex.pdf\n");
        std::ofstream(dir / "template.tex") << "%%XPP_TOOL_INPUT%%\n";

        auto& ls = control->getSettings()->latexSettings;
        ls.genCmd = (dir / "gen.sh").string() + " '{}'";
        ls.globalTemplatePath = dir / "template.tex";
        ls.defaultText = "OLDTEXT";
        control->firePageSelected(page);
    }

    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir, ec);
        ToolFixture::tearDown();
    }

    static void script(const fs::path& path, const std::string& body) {
        std::ofstream(path) << "#!/bin/sh\n" << body;
        fs::permissions(path, fs::perms::owner_all);
    }

    void openGate(int n) { std::ofstream(dir / ("gate" + std::to_string(n))) << "go"; }

    int startedRenders() const {
        std::ifstream in(dir / "count");
        int n = 0;
        in >> n;
        return n;
    }

    const TexImage* insertedFormula() const {
        if (auto* sel = xournal->getSelection()) {
            for (const Element* e: sel->getElementsView()) {
                if (auto* tex = dynamic_cast<const TexImage*>(e)) {
                    return tex;
                }
            }
        }
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            if (auto* tex = dynamic_cast<const TexImage*>(e)) {
                return tex;
            }
        }
        return nullptr;
    }

    fs::path dir;
};
}  // namespace

TEST_F(LatexRender, externalEditorAutoConfirmWaitsForTheRenderOfTheSavedText) {
    script(dir / "editor.sh", "echo NEWTEXT > \"$1\"\n");
    auto& ls = control->getSettings()->latexSettings;
    ls.useExternalEditor = true;
    ls.externalEditorAutoConfirm = true;
    ls.externalEditorCmd = (dir / "editor.sh").string();

    LatexController::insertLatex(page, control.get(), 300, 300);
    // The editor is closed while the render of the old text is still running
    ASSERT_TRUE(waitFor([] {
        auto* open = findButton("Open Editor");
        return open && gtk_widget_get_sensitive(open);
    }));
    // Two processes: the one which renders may need longer to start than the editor to end
    ASSERT_TRUE(waitFor([this] { return startedRenders() == 1; }));

    openGate(0);
    ASSERT_TRUE(waitFor([this] { return startedRenders() == 2 || insertedFormula(); }));
    EXPECT_EQ(insertedFormula(), nullptr) << "inserted before the new text was rendered";

    openGate(1);
    ASSERT_TRUE(waitFor([this] { return insertedFormula() != nullptr; }));
    EXPECT_EQ(insertedFormula()->getText(), "NEWTEXT");
    EXPECT_DOUBLE_EQ(widthOf(*insertedFormula()), 300);
}

TEST_F(LatexRender, builtInDialogCannotBeConfirmedBetweenTwoRenders) {
    LatexController::insertLatex(page, control.get(), 300, 300);
    ASSERT_TRUE(waitFor([this] { return startedRenders() == 1; }));
    auto* box = findInWindows(
            [](GtkWidget* w) { return GTK_IS_TEXT_VIEW(w) && gtk_text_view_get_editable(GTK_TEXT_VIEW(w)); });
    ASSERT_NE(box, nullptr);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(box)), "NEWTEXT", -1);

    auto* ok = findButton("Insert");
    ASSERT_NE(ok, nullptr);

    openGate(0);
    // The second render is started by the callback which ends the first one: from here on the user could click again
    ASSERT_TRUE(waitFor([this] { return startedRenders() == 2; }));
    EXPECT_FALSE(gtk_widget_get_sensitive(ok)) << "could be confirmed although the picture is of the old text";

    openGate(1);
    ASSERT_TRUE(waitFor([ok] { return gtk_widget_get_sensitive(ok); }));
    g_signal_emit_by_name(ok, "clicked");
    ASSERT_TRUE(waitFor([this] { return insertedFormula() != nullptr; }));
    EXPECT_EQ(insertedFormula()->getText(), "NEWTEXT");
    EXPECT_DOUBLE_EQ(widthOf(*insertedFormula()), 300);
}

TEST_F(LatexRender, aButtonSetToLatexWritesInItsOwnColour) {
    script(dir / "gen.sh",
           "cp \"$1\" '" + (dir / "seen.tex").string() + "'\ncp '" + (dir / "0.pdf").string() + "' tex.pdf\n");
    std::ofstream(dir / "template.tex") << "%%XPP_TEXT_COLOR%%\n";
    *control->getSettings()->getButtonConfig(BUTTON_MOUSE_RIGHT) =
            ButtonConfig(TOOL_LATEX, Color(0xff123456U), TOOL_SIZE_NONE, DRAWING_TYPE_DONT_CHANGE, ERASER_TYPE_NONE);
    control->getToolHandler()->loadButtonSettings();
    choose(TOOL_PEN);

    auto* input = GTK_XOURNAL(xournal->getWidget())->input;
    const auto origin = view->getPixelPosition();
    for (auto type: {BUTTON_PRESS_EVENT, BUTTON_RELEASE_EVENT}) {
        InputEvent e;
        e.type = type;
        e.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(xournal->getWidget())));
        e.deviceId = device;
        e.timestamp = type == BUTTON_PRESS_EVENT ? 100 : 150;
        e.relative = {origin.x + 300.0, origin.y + 300.0};
        e.absolute = e.relative;
        e.button = 3;
        e.deviceName = "test device";
        e.deviceClass = INPUT_DEVICE_MOUSE;
        input->dispatchMouseEventForTest(e);
        pump();
    }
    ASSERT_TRUE(waitFor([this] { return fs::exists(dir / "seen.tex") && fs::file_size(dir / "seen.tex") > 0; }));
    std::string written;
    std::ifstream(dir / "seen.tex") >> written;
    EXPECT_EQ(written, "123456");
    EXPECT_EQ(control->getToolHandler()->getToolType(), TOOL_PEN);
}

TEST_F(LatexRender, recolourOfAReplacedDocumentLeavesTheNewOneAlone) {
    std::ifstream in(dir / "0.pdf", std::ios::binary);
    auto tex = std::make_unique<TexImage>();
    ASSERT_TRUE(tex->loadData(std::string(std::istreambuf_iterator<char>(in), {})));
    tex->setText("x");
    const TexImage* raw = tex.get();
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(tex));
    xournal->setSelection(SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view, raw).release());
    control->getStyleController().recolorSelectedTexImages(Color(0xffff0000U));
    ASSERT_TRUE(waitFor([this] { return startedRenders() == 1; }));

    control->clearSelection();
    const auto opened = std::make_shared<bool>(false);  // for a late callback
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdfPath, false, -1,
                                                                         [opened](bool) { *opened = true; });
    ASSERT_TRUE(waitFor([&opened] { return *opened; }));
    ASSERT_FALSE(control->getUndoRedoHandler()->isChanged());

    openGate(0);
    // Nothing tells when a cancelled job is gone: give its callback the time it would need to commit
    xoj::test::runMainLoop(1000);
    EXPECT_FALSE(control->getUndoRedoHandler()->isChanged()) << control->getUndoRedoHandler()->undoDescription();
}

TEST_F(LatexRender, editingFormulaUndoDescriptionIsNotDelete) {
    std::ifstream in(dir / "0.pdf", std::ios::binary);
    auto tex = std::make_unique<TexImage>();
    ASSERT_TRUE(tex->loadData(std::string(std::istreambuf_iterator<char>(in), {})));
    tex->setText("a+b");
    tex->setTransformation(xoj::util::Matrix::TRANSLATION(100, 100));
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(tex));
    ASSERT_FALSE(control->getUndoRedoHandler()->canUndo());

    LatexController::insertLatex(page, control.get(), 110, 110);
    GtkWidget* box = nullptr;
    ASSERT_TRUE(waitFor([&] {
        box = findInWindows(
                [](GtkWidget* w) { return GTK_IS_TEXT_VIEW(w) && gtk_text_view_get_editable(GTK_TEXT_VIEW(w)); });
        return box != nullptr;
    }));
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(box)), "c^2", -1);

    // Replacing non-empty text triggers a render on delete and a second one on insert
    openGate(0);
    openGate(1);
    ASSERT_TRUE(waitFor([this] { return startedRenders() >= 1; }));

    auto* ok = findButton("Update");
    ASSERT_NE(ok, nullptr);
    ASSERT_TRUE(waitFor([ok] { return gtk_widget_get_sensitive(ok); }));
    g_signal_emit_by_name(ok, "clicked");
    ASSERT_TRUE(waitFor([this] {
        const TexImage* f = insertedFormula();
        return f != nullptr && f->getText() == "c^2";
    }));
    control->clearSelectionEndText();
    pump();

    EXPECT_EQ(control->getUndoRedoHandler()->undoDescription(), "Undo: Edit LaTeX");
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(control->getUndoRedoHandler()->redoDescription(), "Redo: Edit LaTeX");
    ASSERT_NE(insertedFormula(), nullptr);
    EXPECT_EQ(insertedFormula()->getText(), "a+b");
}
#endif
