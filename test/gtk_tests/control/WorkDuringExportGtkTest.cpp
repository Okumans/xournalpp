/*
 * Xournal++
 *
 * The user goes on working while an export runs. Each thing they can do, while a real export of each format is held:
 * the files are as the document was when the export was asked for, and the document loses nothing. What an export and a
 * save have in common (files, the bar at the bottom, threads) is further below
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../LatexControllerTestPeer.h"
#include "../TextEditorTestPeer.h"
#include "control/ClipboardController.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "control/exportformat/ExportFormatRegistry.h"
#include "control/exportformat/ExportRunner.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentSaver.h"
#include "control/jobs/AutosaveJob.h"
#include "control/jobs/ExportParameters.h"
#include "control/jobs/SaveJob.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "control/xojfile/LoadHandler.h"
#include "model/BackgroundImage.h"
#include "model/LinkTarget.h"
#include "model/PageBackground.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "undo/UndoRedoHandler.h"
#include "util/Registration.h"

#include "DocumentContent.h"
#include "DocumentEdit.h"
#include "ExportStart.h"
#include "GatedExport.h"
#include "ToolFixture.h"
#include "WaitFor.h"

namespace {

using xoj::test::GatedExport;
using xoj::test::serialise;

bool waitFor(const std::function<bool()>& condition) { return xoj::test::waitFor(condition, 30); }

std::string bytesOf(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

AdwMessageDialog* openDialog() {
    AdwMessageDialog* found = nullptr;
    GList* windows = gtk_window_list_toplevels();
    for (GList* l = windows; l; l = l->next) {
        if (ADW_IS_MESSAGE_DIALOG(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
            found = ADW_MESSAGE_DIALOG(l->data);
        }
    }
    g_list_free(windows);
    return found;
}

/// Heading and body of the open message, which is closed; "" if there is none
std::string takeDialog() {
    AdwMessageDialog* dialog = openDialog();
    if (!dialog) {
        return "";
    }
    const auto plain = [](const char* text, bool isMarkup) {
        char* parsed = nullptr;
        if (text && isMarkup) {
            EXPECT_TRUE(pango_parse_markup(text, -1, 0, nullptr, &parsed, nullptr, nullptr)) << text;
        }
        const std::string result = parsed ? parsed : text ? text : "";
        g_free(parsed);
        return result;
    };
    const std::string text =
            plain(adw_message_dialog_get_heading(dialog), adw_message_dialog_get_heading_use_markup(dialog)) + "\n" +
            plain(adw_message_dialog_get_body(dialog), adw_message_dialog_get_body_use_markup(dialog));
    gtk_window_destroy(GTK_WINDOW(dialog));
    return text;
}

/// A picture of one color
void writePng(const fs::path& file, double red) {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 60, 80);
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgb(cr, red, 0.6, 0.4);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_write_to_png(surface, file.string().c_str());
    cairo_surface_destroy(surface);
}

/// Where an export is held, and with what it is written
struct ExportCase {
    const char* format;
    size_t step;
    PdfExportBackend backend = PdfExportBackend::DEFAULT;
};

/// A notebook with everything an export could share with the window: a PDF, pictures as paper (two pages have the same
/// one, another is linked), a picture, formulas, a shape, a text, layers and links between pages
class WorkDuringExport: public ::testing::Test, public ToolFixture {
public:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        gchar* tmp = g_dir_make_tmp("xoj-work-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);
        ASSERT_NO_FATAL_FAILURE(makeNotebook());
    }

    void TearDown() override {
        if (control) {
            letExportGo();
            waitFor([&] { return !control->getExports().isRunning(); });
            while (takeDialog() != "") {}
            registration.reset();
            tearDown();
        }
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    void makeNotebook() {
        addStroke(200);
        addText("before");
        draw(300);
        LatexControllerTestPeer::insert(control.get(), page, 250, 120);
        pasteImage(0x336699ffU);
        addPngFormula();

        const auto paper = [&](const char* name, double red, bool attach) {
            writePng(dir / name, red);
            BackgroundImage image;
            GError* error = nullptr;
            image.loadFile(dir / name, &error);
            EXPECT_EQ(error, nullptr);
            image.setAttach(attach);
            return PageBackground::ofImage(image);
        };
        const PageBackground shared = paper("shared.png", 0.9, true);
        const PageBackground linked = paper("linked.png", 0.2, false);
        for (size_t i = 1; i <= 4; ++i) {
            control->getPageController().insertPage(std::make_shared<XojPage>(300, 400), i, false);
        }
        const auto pageAt = [&](size_t n) { return control->getDocument()->getPage(n); };
        control->getPageController().setBackground({pageAt(1), pageAt(2)}, shared);
        control->getPageController().setBackground({pageAt(3)}, linked);

        // A layer above, and a hidden one
        showPage(0);
        control->getLayerController()->addNewLayer(false);
        draw(500);
        control->getLayerController()->addNewLayer(false);
        draw(550);
        control->getLayerController()->setLayerVisible(3, false);
        control->getLayerController()->switchToLay(page, 1);
        Stroke* stroke = addStroke(220);
        edit([&] { stroke->setLink(std::make_shared<PageTarget>(pageAt(2)->getId())); });

        save();
        ASSERT_EQ(control->getDocument()->getFilepath(), dir / "own.xopp");
        control->getUndoRedoHandler()->clearContents();
        ASSERT_EQ(control->getDocument()->getPageCount(), 5U);
    }

    Text* addText(const std::string& content) {
        auto element = std::make_unique<Text>();
        element->setText(content);
        element->getFont().setName("Sans");
        element->getFont().setSize(20);
        element->move(100, 400);
        Text* ptr = element.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(element)); });
        page->firePageChanged();
        return ptr;
    }

    void addPngFormula() {
        writePng(dir / "formula.png", 0.5);
        auto formula = std::make_unique<TexImage>();
        EXPECT_TRUE(formula->loadData(bytesOf(dir / "formula.png")));
        formula->setText("x^2");
        formula->move(400, 300);
        EXPECT_NE(formula->getImage(), nullptr);
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(formula)); });
    }

    void pasteImage(guint32 color) {
        GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, true, 8, 40, 30);
        gdk_pixbuf_fill(pixbuf, color);
        control->getClipboardController().clipboardPasteImage(pixbuf);
        g_object_unref(pixbuf);
        settle();
    }

    void settle() {
        control->clearSelectionEndText();
        pump();
    }

    void showPage(size_t n) {
        control->getScrollHandler()->scrollToPage(n);
        pump();
        control->firePageSelected(n);
        pump();
    }

    /// Press, move through the points, release
    void gesture(ToolType tool, std::initializer_list<std::pair<double, double>> points) {
        choose(tool);
        XojPageView* v = xournal->getViewFor(control->getCurrentPageNo());
        ASSERT_NE(v, nullptr);
        v->onButtonPressEvent(pos(points.begin()->first, points.begin()->second));
        for (const auto& [x, y]: points) {
            v->onMotionNotifyEvent(pos(x, y));
        }
        v->onButtonReleaseEvent(pos((points.end() - 1)->first, (points.end() - 1)->second));
        pump();
    }
    void draw(double y) { gesture(TOOL_PEN, {{60, y}, {120, y + 10}, {200, y}}); }

    /// As the menu, the toolbar and the keys do it. Nothing happens if the action is grey
    void activate(Action action) {
        EXPECT_TRUE(control->getActionDatabase()->isActionEnabled(action)) << "the action is grey";
        control->getActionDatabase()->fireActivateAction(action);
        pump();
    }

    /// Returns once the file is there
    void save() {
        const auto done = std::make_shared<bool>(false);  // May come after the test, if it fails
        control->getDocument()->getFilepath().empty() ?
                saveAs(dir / "own.xopp", [done](bool) { *done = true; }) :
                control->getDocumentSaver().save([done](bool) { *done = true; });
        EXPECT_TRUE(waitFor([&] { return *done && !control->isBlocked(); })) << "the save waits for the export";
    }
    /// After the user has chosen the file
    void saveAs(const fs::path& file, std::function<void(bool)> callback) {
        auto* job = new SaveJob(control.get(), std::move(callback), file);
        control->getScheduler()->addJob(job, JOB_PRIORITY_URGENT);
        job->unref();
    }

    /// The loaded notebook of a file
    std::string contentOfNotebook(const fs::path& file) {
        std::vector<std::string> errors;
        LoadHandler loader(&errors);
        const auto doc = loader.loadDocument(file);
        EXPECT_TRUE(errors.empty()) << errors.front();
        return doc ? serialise(*doc) : "";
    }

    std::unique_ptr<ExportParameters> parameters(const ExportCase& how) {
        auto parameters = xoj::test::exportParameters(control.get(), how.format);
        EXPECT_NE(parameters->format, nullptr) << how.format;
        parameters->pdfExportBackend = how.backend;
        parameters->qualityParameter = {EXPORT_QUALITY_DPI, 72};
        return parameters;
    }
    fs::path targetIn(const char* folder, const ExportCase& how) {
        std::error_code ec;
        fs::remove_all(dir / folder, ec);
        fs::create_directories(dir / folder);
        const auto format = control->getExports().getFormats().find(how.format);
        return dir / folder / (std::string("out.") + format->getFileType().extension);
    }

    /// What the export would write now
    std::string contentToExport(const ExportCase& how) {
        xoj::test::startExport(control.get(), targetIn("reference", how), parameters(how));
        EXPECT_TRUE(waitFor([&] { return !control->getExports().isRunning(); }));
        EXPECT_EQ(takeDialog(), "");
        return xoj::test::contentOfFolder(dir / "reference");
    }

    /// Returns once the export is held
    void startHeldExport(const ExportCase& how) { startHeldExport(how, targetIn("out", how)); }
    void startHeldExport(const ExportCase& how, const fs::path& target) {
        auto params = parameters(how);
        gated = std::make_shared<GatedExport>(params->format, how.step);
        registration.reset();
        registration = control->getExports().getFormats().add(gated);
        params->format = gated;
        xoj::test::startExport(control.get(), target, std::move(params));
        ASSERT_TRUE(waitFor([&] { return gated->isHeld(); }));
    }
    void letExportGo() {
        if (gated) {
            gated->release();
        }
    }
    void finishExport() {
        letExportGo();
        ASSERT_TRUE(waitFor([&] { return !control->getExports().isRunning(); }));
    }

    const char* barText() { return gtk_label_get_text(GTK_LABEL(window->get("lbState"))); }
    bool isBarShown() { return gtk_widget_get_mapped(GTK_WIDGET(window->get("lbState"))); }

    fs::path dir;
    std::shared_ptr<GatedExport> gated;
    xoj::util::Registration registration;
};

// --- everything the user does to the document

struct Work {
    const char* name;
    std::function<void(WorkDuringExport&)> run;
    bool changes = true;  ///< the document
};

void PrintTo(const Work& work, std::ostream* out) { *out << work.name; }

const Work WORK[] = {
        {"undo", [](auto& t) { t.activate(Action::UNDO); }},
        {"redo", [](auto& t) { t.activate(Action::REDO); }},
        {"draw", [](auto& t) { t.draw(650); }},
        {"erase", [](auto& t) { t.gesture(TOOL_ERASER, {{100, 190}, {100, 200}, {100, 205}, {100, 240}}); }},
        {"drawShape",
         [](auto& t) {
             t.choose(TOOL_SHAPE);
             t.gesture(TOOL_SHAPE, {{300, 500}, {350, 550}, {420, 600}});
         }},
        {"deleteSelection",
         [](auto& t) {
             t.gesture(TOOL_SELECT_RECT, {{50, 150}, {300, 200}, {550, 420}});
             t.activate(Action::DELETE);
         }},
        {"moveSelection",
         [](auto& t) {
             t.gesture(TOOL_SELECT_RECT, {{50, 150}, {300, 200}, {550, 420}});
             EditSelection* selection = t.xournal->getSelection();
             ASSERT_NE(selection, nullptr);
             selection->moveSelection(30, 40, true);
             t.settle();
             t.settle();
         }},
        {"pasteImage", [](auto& t) { t.pasteImage(0xcc2200ffU); }},
        {"insertFormula", [](auto& t) { LatexControllerTestPeer::insert(t.control.get(), t.page, 100, 700); }},
        {"newText",
         [](auto& t) {
             t.choose(TOOL_TEXT);
             t.view->startText(300, 700);
             TextEditorTestPeer::commitString(t.view->getTextEditor(), "new words");
             t.settle();
         }},
        {"editText",
         [](auto& t) {
             t.choose(TOOL_TEXT);
             t.view->startText(105, 405);
             TextEditor* editor = t.view->getTextEditor();
             ASSERT_NE(editor, nullptr);
             TextEditorTestPeer::moveCursorToEnd(editor);
             TextEditorTestPeer::commitString(editor, " and after");
             t.settle();
         }},
        {"newPage", [](auto& t) { t.activate(Action::NEW_PAGE_AFTER); }},
        {"duplicatePage", [](auto& t) { t.activate(Action::DUPLICATE_PAGE); }},
        {"deletePage", [](auto& t) { t.activate(Action::DELETE_PAGE); }},
        {"deletePageWithASharedPicture",
         [](auto& t) {
             t.showPage(1);
             t.activate(Action::DELETE_PAGE);
         }},
        {"movePage", [](auto& t) { t.activate(Action::MOVE_PAGE_TOWARDS_END); }},
        {"rotatePage", [](auto& t) { t.activate(Action::ROTATE_PAGE_CW); }},
        {"rotatePageWithAPicture",
         [](auto& t) {
             t.showPage(2);
             t.activate(Action::ROTATE_PAGE_CW);
         }},
        {"paperOfThePdfPage",
         [](auto& t) {
             t.control->getPageBackgroundChangeController()->changeBackground({t.page}, PageType("lined"));
             t.pump();
         }},
        {"paperOfAllPages",
         [](auto& t) {
             t.control->getPageBackgroundChangeController()->applyBackgroundToAllPages(PageType("graph"));
             t.pump();
         }},
        {"paperColor",
         [](auto& t) {
             const PageRef page = t.control->getDocument()->getPage(4);
             t.control->getPageController().setBackgroundColor(page, Color(0xffaabbccU));
             t.pump();
         }},
        {"pictureAsPaper",
         [](auto& t) {
             writePng(t.dir / "other.png", 0.1);
             BackgroundImage image;
             GError* error = nullptr;
             image.loadFile(t.dir / "other.png", &error);
             ASSERT_EQ(error, nullptr);
             image.setAttach(true);
             t.control->getPageController().setBackground({t.control->getDocument()->getPage(1)},
                                                          PageBackground::ofImage(image));
             t.pump();
         }},
        // Gives the document another PDF, made of both
        {"insertPagesOfAnotherPdf",
         [](auto& t) {
             const fs::path other = t.dir / "other.pdf";
             cairo_surface_t* surface = cairo_pdf_surface_create(other.string().c_str(), 300, 300);
             cairo_t* cr = cairo_create(surface);
             cairo_rectangle(cr, 50, 50, 100, 100);
             cairo_fill(cr);
             cairo_show_page(cr);
             cairo_destroy(cr);
             cairo_surface_destroy(surface);
             EXPECT_EQ(t.control->getPageController().insertPdfPages(other, {0}, 0), "");
             t.pump();
         }},
        {"newLayer",
         [](auto& t) {
             t.activate(Action::LAYER_NEW_ABOVE_CURRENT);
             t.draw(620);
         }},
        {"deleteLayer", [](auto& t) { t.activate(Action::LAYER_DELETE); }},
        {"copyLayer", [](auto& t) { t.activate(Action::LAYER_COPY); }},
        {"moveLayer", [](auto& t) { t.activate(Action::LAYER_MOVE_UP); }},
        {"mergeLayer",
         [](auto& t) {
             t.control->getLayerController()->switchToLay(t.page, 2);
             t.pump();
             t.activate(Action::LAYER_MERGE_DOWN);
         }},
        {"renameLayer",
         [](auto& t) {
             t.control->getLayerController()->renameLayer(1, "another name");
             t.pump();
         }},
        {"hideLayers",
         [](auto& t) {  // Not in the file, but in an export
             t.activate(Action::LAYER_HIDE_ALL);
             EXPECT_FALSE(t.page->isLayerVisible(1));
         },
         false},
        {"showLayers",
         [](auto& t) {
             t.activate(Action::LAYER_SHOW_ALL);
             EXPECT_TRUE(t.page->isLayerVisible(3));
         },
         false},
        {"save",
         [](auto& t) {
             t.save();
             EXPECT_FALSE(t.control->getUndoRedoHandler()->isChanged());
             EXPECT_EQ(t.contentOfNotebook(t.dir / "own.xopp"), serialise(*t.control->getDocument()));
         },
         false},
        // The pictures of the paper get names beside the new file
        {"saveUnderAnotherName",
         [](auto& t) {
             const auto done = std::make_shared<bool>(false);
             t.saveAs(t.dir / "new name.xopp", [done](bool ok) { *done = ok; });
             EXPECT_TRUE(waitFor([&] { return *done && !t.control->isBlocked(); }));
             EXPECT_EQ(t.control->getDocument()->getFilepath(), t.dir / "new name.xopp");
             EXPECT_EQ(t.contentOfNotebook(t.dir / "new name.xopp"), serialise(*t.control->getDocument()));
         },
         false},
        {"drawAndSave",
         [](auto& t) {
             t.draw(640);
             t.save();
             EXPECT_EQ(t.contentOfNotebook(t.dir / "own.xopp"), serialise(*t.control->getDocument()));
         }},
        {"many",
         [](auto& t) {
             t.draw(640);
             t.activate(Action::UNDO);
             t.activate(Action::UNDO);
             t.activate(Action::DUPLICATE_PAGE);
             t.activate(Action::ROTATE_PAGE_CW);
             t.save();
             t.showPage(0);
             t.activate(Action::DELETE_PAGE);
             t.activate(Action::UNDO);
             t.activate(Action::UNDO);
             t.activate(Action::REDO);
         }},
};

class WorkDuringExportOf: public WorkDuringExport, public ::testing::WithParamInterface<Work> {};

TEST_P(WorkDuringExportOf, theFilesAreOfTheBeginningAndTheDocumentLosesNothing) {
    const Work& work = GetParam();
    const ExportCase cases[] = {
            {"pdf", GatedExport::BEGINNING},
            {"pdf", 1},
            {"pdf", GatedExport::BEGINNING, PdfExportBackend::CAIRO},
            {"pdf", 1, PdfExportBackend::CAIRO},
            {"png", GatedExport::BEGINNING},
            {"png", 1},
            {"svg", GatedExport::BEGINNING},
            {"xopp-legacy", GatedExport::BEGINNING},
            {"xoj", GatedExport::BEGINNING},
    };
    UndoRedoHandler* history = control->getUndoRedoHandler();
    const std::string base = serialise(*control->getDocument());
    for (const ExportCase& how: cases) {
        SCOPED_TRACE(std::string(how.format) + (how.step ? ", half way" : "") +
                     (how.backend == PdfExportBackend::CAIRO ? ", cairo" : ""));
        showPage(0);
        control->getLayerController()->switchToLay(page, 1);
        draw(450);
        draw(470);
        activate(Action::UNDO);  // So that there is something to redo
        const std::string expected = contentToExport(how);
        const std::string before = serialise(*control->getDocument());

        ASSERT_NO_FATAL_FAILURE(startHeldExport(how));
        EXPECT_FALSE(control->isBlocked());
        work.run(*this);
        if (HasFatalFailure()) {
            return;
        }
        ASSERT_TRUE(control->getExports().isRunning());
        const std::string after = serialise(*control->getDocument());
        EXPECT_EQ(before != after, work.changes);
        ASSERT_NO_FATAL_FAILURE(finishExport());
        EXPECT_EQ(takeDialog(), "");

        const std::string got = xoj::test::contentOfFolder(dir / "out");
        EXPECT_TRUE(got == expected) << "another file than before the work\n"
                                     << xoj::test::firstDifference(expected, got);
        const std::string end = serialise(*control->getDocument());
        EXPECT_TRUE(end == after) << "the end of the export changes the document\n"
                                  << xoj::test::firstDifference(after, end);
        const auto state = history->captureState();
        for (int n = 0; history->canUndo() && n < 100; ++n) {
            activate(Action::UNDO);
        }
        const std::string undone = serialise(*control->getDocument());
        EXPECT_TRUE(undone == base) << "undo does not give back the document\n"
                                    << xoj::test::firstDifference(base, undone);
        for (int n = 0; history->captureState() != state && history->canRedo() && n < 100; ++n) {
            activate(Action::REDO);
        }
        const std::string redone = serialise(*control->getDocument());
        EXPECT_TRUE(redone == after) << "redo does not give back the work\n"
                                     << xoj::test::firstDifference(after, redone);
        for (int n = 0; history->canUndo() && n < 100; ++n) {
            activate(Action::UNDO);
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Work, WorkDuringExportOf, ::testing::ValuesIn(WORK),
                         [](const auto& info) { return std::string(info.param.name); });

/// The text is not in the document yet when the export ends, and the user types on
TEST_F(WorkDuringExport, typingGoesOnAcrossTheEndOfTheExport) {
    const ExportCase how{"pdf", GatedExport::BEGINNING};
    const std::string expected = contentToExport(how);
    ASSERT_NO_FATAL_FAILURE(startHeldExport(how));
    choose(TOOL_TEXT);
    view->startText(105, 405);
    TextEditor* editor = view->getTextEditor();
    ASSERT_NE(editor, nullptr);
    TextEditorTestPeer::moveCursorToEnd(editor);
    TextEditorTestPeer::commitString(editor, " during");
    ASSERT_NO_FATAL_FAILURE(finishExport());

    ASSERT_EQ(view->getTextEditor(), editor) << "the end of the export ends the text";
    TextEditorTestPeer::commitString(editor, " and after");
    settle();
    EXPECT_NE(serialise(*control->getDocument()).find("before during and after"), std::string::npos);
    EXPECT_EQ(xoj::test::contentOfFolder(dir / "out"), expected);
}

/// A line which is being drawn when the export ends is whole
TEST_F(WorkDuringExport, aLineGoesOnAcrossTheEndOfTheExport) {
    ASSERT_NO_FATAL_FAILURE(startHeldExport({"pdf", 1}));
    const size_t before = elementCount();
    choose(TOOL_PEN);
    view->onButtonPressEvent(pos(60, 640));
    view->onMotionNotifyEvent(pos(100, 640));
    ASSERT_NO_FATAL_FAILURE(finishExport());
    view->onMotionNotifyEvent(pos(200, 640));
    view->onButtonReleaseEvent(pos(200, 640));
    pump();
    ASSERT_EQ(elementCount(), before + 1);
    const auto box = page->getSelectedLayer()->getElementsView().back()->getBoundingBox();
    EXPECT_LT(box.x, 65);
    EXPECT_GT(box.x + box.width, 195);
}

TEST_F(WorkDuringExport, anAutosaveIsWrittenDuringTheExport) {
    const ExportCase how{"pdf", GatedExport::BEGINNING};
    const std::string expected = contentToExport(how);
    ASSERT_NO_FATAL_FAILURE(startHeldExport(how));
    draw(640);
    const fs::path file = dir / ".own.autosave.xopp";
    ASSERT_FALSE(fs::exists(file));
    auto* job = new AutosaveJob(control->getAutosave());
    control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    EXPECT_TRUE(waitFor([&] { return fs::exists(file); })) << "the autosave waits for the export";
    EXPECT_EQ(contentOfNotebook(file), serialise(*control->getDocument()));
    EXPECT_TRUE(control->getExports().isRunning());
    ASSERT_NO_FATAL_FAILURE(finishExport());
    EXPECT_EQ(xoj::test::contentOfFolder(dir / "out"), expected);
}

// --- what an export and a save have in common

/// What is saved is what the document holds, and not what the export reads
TEST_F(WorkDuringExport, aSaveWritesTheNewWorkAndTheBarGoesOnWithTheExport) {
    ASSERT_NO_FATAL_FAILURE(startHeldExport({"pdf", 1}));
    draw(640);
    EXPECT_STREQ(barText(), "Exporting \"out.pdf\": page 1 of 5");
    const auto done = std::make_shared<bool>(false);
    control->getDocumentSaver().save([done](bool ok) { *done = ok; });
    EXPECT_TRUE(control->isBlocked()) << "for the time of the save";
    EXPECT_STREQ(barText(), "Exporting \"out.pdf\": page 1 of 5") << "what takes longer is shown";
    ASSERT_TRUE(waitFor([&] { return *done && !control->isBlocked(); }));
    EXPECT_TRUE(control->getExports().isRunning());
    EXPECT_TRUE(isBarShown());
    EXPECT_STREQ(barText(), "Exporting \"out.pdf\": page 1 of 5");
    EXPECT_TRUE(gtk_widget_get_visible(GTK_WIDGET(window->get("btCancelExport"))));

    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    const auto saved = loader.loadDocument(dir / "own.xopp");
    ASSERT_NE(saved, nullptr);
    EXPECT_EQ(saved->getPage(0)->getLayersView().front()->getElementsView().size(), elementCount());
    ASSERT_NO_FATAL_FAILURE(finishExport());
    EXPECT_FALSE(isBarShown());
}

/// The export would replace the notebook with its own file a moment later, and the next save a notebook with a picture
TEST_F(WorkDuringExport, aSaveOntoTheFileOfTheExportIsRefused) {
    const fs::path target = dir / "both.xopp";
    ASSERT_NO_FATAL_FAILURE(startHeldExport({"xopp-legacy", GatedExport::BEGINNING}, target));
    for (const fs::path& name: {target, dir / "." / "both.xopp"}) {
        const auto result = std::make_shared<int>(-1);
        saveAs(name, [result](bool ok) { *result = ok; });
        ASSERT_TRUE(waitFor([&] { return *result != -1 && openDialog(); }));
        EXPECT_EQ(*result, 0);
        EXPECT_NE(takeDialog().find("An export is still writing \"both.xopp\". Save under another name, or once it is "
                                    "done."),
                  std::string::npos);
    }
    EXPECT_FALSE(fs::exists(target));
    EXPECT_EQ(control->getDocument()->getFilepath(), dir / "own.xopp");
    ASSERT_NO_FATAL_FAILURE(finishExport());
    EXPECT_TRUE(fs::exists(target));
    EXPECT_EQ(takeDialog(), "");
    const auto done = std::make_shared<bool>(false);
    saveAs(target, [done](bool ok) { *done = ok; });
    EXPECT_TRUE(waitFor([&] { return *done; })) << "once the export is done it may";
}

/// The same file by another way to its folder, which is not there yet: no name tells that it is the same
TEST_F(WorkDuringExport, aSaveThroughALinkOntoTheFileOfTheExportIsRefused) {
    fs::create_directories(dir / "real");
    std::error_code ec;
    fs::create_directory_symlink(dir / "real", dir / "link", ec);
    if (ec) {
        GTEST_SKIP() << "no links here";
    }
    for (const bool isExportByLink: {false, true}) {
        SCOPED_TRACE(isExportByLink);
        fs::remove(dir / "real" / "both.xopp", ec);
        ASSERT_NO_FATAL_FAILURE(startHeldExport({"xopp-legacy", GatedExport::BEGINNING},
                                                dir / (isExportByLink ? "link" : "real") / "both.xopp"));
        const auto result = std::make_shared<int>(-1);
        saveAs(dir / (isExportByLink ? "real" : "link") / "both.xopp", [result](bool ok) { *result = ok; });
        EXPECT_TRUE(waitFor([&] { return *result != -1 && !control->isBlocked(); }));
        EXPECT_EQ(*result, 0);
        EXPECT_NE(takeDialog().find("An export is still writing"), std::string::npos);
        EXPECT_EQ(control->getDocument()->getFilepath(), dir / "own.xopp");
        ASSERT_NO_FATAL_FAILURE(finishExport());
        EXPECT_EQ(takeDialog(), "") << "the export fails instead";
        edit([&] { control->getDocument()->setFilepath(dir / "own.xopp"); });
    }
    fs::remove(dir / "link", ec);
}

/// A link to the file itself, which is there already
TEST_F(WorkDuringExport, aSaveOntoALinkToTheFileOfTheExportIsRefused) {
    const fs::path target = dir / "both.xopp";
    std::ofstream(target) << "an older export";
    std::error_code ec;
    fs::create_symlink(target, dir / "shortcut.xopp", ec);
    if (ec) {
        GTEST_SKIP() << "no links here";
    }
    ASSERT_NO_FATAL_FAILURE(startHeldExport({"xopp-legacy", GatedExport::BEGINNING}, target));
    const auto result = std::make_shared<int>(-1);
    saveAs(dir / "shortcut.xopp", [result](bool ok) { *result = ok; });
    EXPECT_TRUE(waitFor([&] { return *result != -1 && !control->isBlocked(); }));
    EXPECT_EQ(*result, 0);
    EXPECT_NE(takeDialog().find("An export is still writing"), std::string::npos);
    ASSERT_NO_FATAL_FAILURE(finishExport());
    EXPECT_EQ(takeDialog(), "") << "the export fails instead";
}

/// The attachments of the file which the export replaces are removed with it: not one which the notebook uses by now
TEST_F(WorkDuringExport, anExportKeepsAnAttachmentWhichTheNotebookUsesByNow) {
    const fs::path target = dir / "old.xoj";
    std::ofstream(target) << "an old notebook";
    const fs::path picture = dir / "old.xoj.bg_1.png";
    writePng(picture, 0.7);
    const std::string before = bytesOf(picture);
    ASSERT_NO_FATAL_FAILURE(startHeldExport({"xoj", GatedExport::BEGINNING}, target));
    BackgroundImage image;
    GError* error = nullptr;
    image.loadFile(picture, &error);
    ASSERT_EQ(error, nullptr);
    control->getPageController().setBackground({control->getDocument()->getPage(4)}, PageBackground::ofImage(image));
    ASSERT_NO_FATAL_FAILURE(finishExport());
    EXPECT_EQ(bytesOf(picture), before) << "the paper of a page is gone";
}

/// It was no file of the notebook when the export began
TEST_F(WorkDuringExport, anExportDoesNotReplaceWhatTheNotebookNeedsByNow) {
    for (const char* format: {"png", "pdf", "xoj"}) {
        for (const bool isPaper: {false, true}) {
            if (isPaper && std::string(format) != "png") {
                continue;
            }
            SCOPED_TRACE(std::string(format) + (isPaper ? ", as the paper of a page" : ", as the notebook"));
            const fs::path target = dir / (std::string("needed.") + format);
            if (isPaper) {
                writePng(target, 0.7);
            } else {
                std::ofstream(target) << "the work of the user";
            }
            const std::string before = bytesOf(target);
            auto params = parameters({format, 0});
            params->pageRanges = {{0, 0}};  // A single picture has the name which was asked for
            gated = std::make_shared<GatedExport>(params->format, GatedExport::BEFORE_REPLACING);
            registration.reset();
            registration = control->getExports().getFormats().add(gated);
            params->format = gated;
            xoj::test::startExport(control.get(), target, std::move(params));
            ASSERT_TRUE(waitFor([&] { return gated->isHeld(); }));

            if (isPaper) {
                BackgroundImage image;
                GError* error = nullptr;
                image.loadFile(target, &error);
                ASSERT_EQ(error, nullptr);
                control->getPageController().setBackground({control->getDocument()->getPage(4)},
                                                           PageBackground::ofImage(image));
            } else {
                edit([&] { control->getDocument()->setFilepath(target); });
            }
            ASSERT_NO_FATAL_FAILURE(finishExport());
            EXPECT_EQ(bytesOf(target), before) << "replaced";
            EXPECT_NE(takeDialog(), "") << "the user is not told";
            edit([&] { control->getDocument()->setFilepath(dir / "own.xopp"); });
        }
    }
    for (const auto& entry: fs::directory_iterator(dir)) {
        EXPECT_EQ(entry.path().string().find(".part"), std::string::npos) << entry.path();
    }
}

/// Not the first picture of several: nothing at all is replaced
TEST_F(WorkDuringExport, anExportOfSeveralPicturesDoesNotReplaceTheOneWhichIsNeeded) {
    const fs::path folder = dir / "pictures";
    fs::create_directories(folder);
    for (int n = 1; n <= 5; ++n) {
        writePng(folder / ("many-" + std::to_string(n) + ".png"), 0.1 * n);
    }
    const std::string before = xoj::test::contentOfFolder(folder);
    ASSERT_NO_FATAL_FAILURE(startHeldExport({"png", GatedExport::BEFORE_REPLACING}, folder / "many.png"));
    BackgroundImage image;
    GError* error = nullptr;
    image.loadFile(folder / "many-3.png", &error);
    ASSERT_EQ(error, nullptr);
    control->getPageController().setBackground({control->getDocument()->getPage(4)}, PageBackground::ofImage(image));
    ASSERT_NO_FATAL_FAILURE(finishExport());
    EXPECT_TRUE(xoj::test::contentOfFolder(folder) == before) << "replaced";
    EXPECT_NE(takeDialog(), "") << "the user is not told";
}

/// Saying so after the dialog has been filled in would be late
TEST_F(WorkDuringExport, aSecondExportIsRefusedBeforeItAsksAnything) {
    ASSERT_NO_FATAL_FAILURE(startHeldExport({"pdf", GatedExport::BEGINNING}));
    for (const Action action: {Action::EXPORT_AS_PDF, Action::EXPORT_AS, Action::EXPORT_SELECTED_PAGES}) {
        GList* before = gtk_window_list_toplevels();
        control->getActionDatabase()->fireActivateAction(action);
        pump();
        GList* after = gtk_window_list_toplevels();
        EXPECT_EQ(g_list_length(after), g_list_length(before) + 1) << "the message alone";
        g_list_free(before);
        g_list_free(after);
        EXPECT_NE(takeDialog().find("\"out.pdf\" is still being written. Export again once it is done."),
                  std::string::npos);
    }
}

TEST_F(WorkDuringExport, theEndOfTheExportLeavesTheKeyboardWhereItIs) {
    ASSERT_NO_FATAL_FAILURE(startHeldExport({"png", 1}));
    auto* entry = gtk_entry_new();
    auto* box = GTK_WIDGET(window->get("popoverAnchor"));
    gtk_box_append(GTK_BOX(box), entry);
    ASSERT_TRUE(gtk_widget_grab_focus(entry));
    GtkWidget* focus = gtk_window_get_focus(control->getGtkWindow());
    ASSERT_TRUE(gtk_widget_is_ancestor(focus, entry));
    ASSERT_NO_FATAL_FAILURE(finishExport());
    EXPECT_EQ(gtk_window_get_focus(control->getGtkWindow()), focus);
    gtk_box_remove(GTK_BOX(box), entry);
}

/// The names of the pictures of the paper are given anew by a save, for the pages of the window alone
TEST_F(WorkDuringExport, theCopySharesNothingWhichASaveOrADrawingChanges) {
    const Document& live = *control->getDocument();
    const OutputSource source = control->handToOutput();
    const Document& copy = *source.document();

    const fs::path name = copy.getPage(1)->getBackgroundImage().getFilepath();
    BackgroundImage image = live.getPage(1)->getBackgroundImage();
    image.setFilepath(dir / "renamed.png");
    image.setAttach(false);
    EXPECT_EQ(live.getPage(1)->getBackgroundImage().getFilepath(), dir / "renamed.png");
    EXPECT_EQ(copy.getPage(1)->getBackgroundImage().getFilepath(), name);
    EXPECT_TRUE(copy.getPage(1)->getBackgroundImage().isAttached());
    EXPECT_EQ(copy.getPage(1)->getBackgroundImage(), copy.getPage(2)->getBackgroundImage())
            << "a picture which pages share would be written twice";
    EXPECT_EQ(copy.getPage(1)->getBackgroundImage().getPixbuf(), image.getPixbuf()) << "the pixels never change";
    EXPECT_EQ(copy.getPage(4)->getBackgroundColor(), live.getPage(4)->getBackgroundColor());

    const auto pngFormula = [](const Document& doc) -> const TexImage* {
        for (const Element* e: doc.getPage(0)->getLayersView().front()->getElementsView()) {
            if (e->getType() == ELEMENT_TEXIMAGE && static_cast<const TexImage*>(e)->getImage()) {
                return static_cast<const TexImage*>(e);
            }
        }
        return nullptr;
    };
    const TexImage* mine = pngFormula(live);
    const TexImage* its = pngFormula(copy);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(its, nullptr);
    EXPECT_NE(mine->getImage(), its->getImage()) << "cairo changes a picture which is drawn from";
    const auto pixels = [](const TexImage* t) {
        return xoj::test::sumOf(cairo_image_surface_get_data(t->getImage()),
                                static_cast<size_t>(cairo_image_surface_get_stride(t->getImage())) *
                                        static_cast<size_t>(cairo_image_surface_get_height(t->getImage())));
    };
    EXPECT_EQ(pixels(mine), pixels(its));
}

}  // namespace
