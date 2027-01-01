/*
 * Xournal++
 *
 * Every command which reads or edits a document, with a selection open and without: the document comes out the same.
 * And every command on the selection itself: which elements lie where afterwards, and that undo takes it back.
 *
 * A new command is one entry in the table it belongs to.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <regex>
#include <shared_mutex>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/ExportStart.h"
#include "../../unit_tests/control/XoppXml.h"
#include "../PageViewTestPeer.h"
#include "../plugin/LuaApiFixture.h"
#include "control/ClipboardController.h"
#include "control/CrashHandler.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/AutosaveJob.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "control/stylebar/StyleBarController.h"
#include "control/tools/EditSelection.h"
#include "control/toolstyle/StyleController.h"  // for StyleController
#include "control/xojfile/SaveHandler.h"
#include "model/DocumentWrite.h"
#include "model/LinkTarget.h"
#include "model/PageTransform.h"
#include "model/PaperSize.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/Text.h"
#include "pdf/base/XojPdfDocument.h"
#include "pdf/base/XojPdfPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"
#include "view/DocumentView.h"

#include "ToolFixture.h"
#include "config.h"

namespace {

/**
 * Two pages. The second one is shown, with three layers, of which the middle one is in use:
 *    top     g h
 *    middle  c d e T R W f       d, T and R get selected; the arrow W is bound to R
 *    bottom  a b
 * a to h are strokes of 2, 3, ... points, so that a copy, or one in another colour, has the same name. T is a text, R a
 * rectangle.
 */
class SelectionCommandsGtk: public ::testing::Test, protected ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        dir = fs::path(g_get_tmp_dir()) / ("xoj-selection-commands-" + std::to_string(getpid()));
        fs::create_directories(dir);
    }
    void TearDown() override {
        if (control) {
            control->clearSelectionEndText();
            tearDown();
            fs::remove_all(dir);
        }
    }

    void showPage(size_t n) {
        control->getScrollHandler()->scrollToPage(n);
        pump();
        control->firePageSelected(n);
        pump();
    }

    static ElementPtr stroke(char name) {
        auto s = std::make_unique<Stroke>();
        s->setWidth(3);
        const double y = 60 + 40.0 * (name - 'a');
        for (int i = 0; i < name - 'a' + 2; ++i) {
            s->addPoint(Point(80 + 20.0 * i, y));
        }
        return s;
    }

    void prepare() {
        control->clearSelectionEndText();
        pump();
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        pump();
        control->getDocument()->setFilepath(dir / "document.xopp");
        // A document which is opened is fitted to the window, again after each change of its size
        control->getZoomControl()->setZoomFitMode(false);
        control->getZoomControl()->setZoom(1.0);
        control->getPageBackgroundChangeController()->insertNewPage(1);
        pump();
        showPage(1);
        page = control->getDocument()->getPage(1);
        view = xournal->getViewFor(1);
        control->getLayerController()->addNewLayer(false);
        control->getLayerController()->addNewLayer(false);
        control->getLayerController()->switchToLay(control->getLayerController()->getCurrentPage(), 2);
        edit([&](const DocumentWrite& write) {
            const auto& layers = page->getLayers();
            for (const char c: {'a', 'b'}) {
                layers[0]->addElement(write, stroke(c));
            }
            for (const char c: {'c', 'd', 'e'}) {
                layers[1]->addElement(write, stroke(c));
            }
            auto text = std::make_unique<Text>();
            text->setFont(XojFont("Sans", 12));
            text->setText("hello");
            text->move(300, 100);
            layers[1]->addElement(write, std::move(text));
            auto box = Shape::makeClosed(ShapeKind::Rectangle, {{360, 240}, 100, 60, 0}, Color(0x112233U), {});
            const ShapeId id = box->getId();
            layers[1]->addElement(write, std::move(box));
            auto arrow =
                    Shape::makeLinear(ShapeKind::Arrow, std::vector<xoj::util::Point<double>>{{500, 400}, {380, 270}},
                                      Color(0x112233U), {});
            arrow->setBinding(ShapeEnd::End, {id});
            layers[1]->addElement(write, std::move(arrow));
            layers[1]->addElement(write, stroke('f'));
            xoj::shape::rerouteBindings(*layers[1], xoj::shape::LayerBindingTargets(*layers[1]));
            for (const char c: {'g', 'h'}) {
                layers[2]->addElement(write, stroke(c));
            }
        });
        page->firePageChanged();
        pump();
        ASSERT_EQ(control->getZoomControl()->getZoom(), 1.0);
        control->getUndoRedoHandler()->clearContents();
    }

    static char nameOf(const Element& e) {
        if (const auto* s = dynamic_cast<const Stroke*>(&e)) {
            return static_cast<char>('a' + s->getPointCount() - 2);
        }
        if (e.getType() == ELEMENT_TEXT) {
            return 'T';
        }
        if (const auto* s = dynamic_cast<const Shape*>(&e)) {
            return s->isClosed() ? 'R' : 'W';
        }
        return '?';
    }

    const Element* find(char name) const {
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            if (nameOf(*e) == name) {
                return e;
            }
        }
        return nullptr;
    }

    EditSelection* select(const std::string& names) {
        InsertionOrderRef refs;
        for (const char name: names) {
            const Element* e = find(name);
            refs.emplace_back(e, page->getSelectedLayer()->indexOf(e));
        }
        std::sort(refs.begin(), refs.end());
        auto selection = SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, std::move(refs));
        xournal->setSelection(selection.release());
        pump();
        return xournal->getSelection();
    }

    /// The elements as they would be saved: "page 1 | layer 1, layer 2 | ..."
    std::string where() const {
        std::string out;
        Document* doc = control->getDocument();
        std::shared_lock lock(*doc);
        std::vector<ElementPtr> copies;
        for (size_t i = 0; i < doc->getPageCount(); ++i) {
            out += i ? " | " : "";
            bool first = true;
            for (const Layer* l: doc->getPage(i)->getLayers()) {
                out += first ? "" : ", ";
                first = false;
                for (const Element* e: doc->getElementsToSave(l, copies)) {
                    out += nameOf(*e);
                }
            }
        }
        return out;
    }

    /// What does not depend on the run: ids are numbered in the order they come, and the preview picture is left out
    static std::string plain(std::string xml) {
        xml = std::regex_replace(xml, std::regex("<preview>[^<]*</preview>|<title>[^<]*</title>"), "");
        std::map<std::string, std::string> ids;
        const std::regex id("\"([0-9a-f]{16})\"");
        std::string out;
        auto from = xml.cbegin();
        for (std::sregex_iterator it(xml.begin(), xml.end(), id), end; it != end; ++it) {
            const std::string& name = ids.emplace((*it)[1].str(), "id" + std::to_string(ids.size() + 1)).first->second;
            out.append(from, (*it)[0].first).append("\"" + name + "\"");
            from = (*it)[0].second;
        }
        return out.append(from, xml.cend());
    }

    std::string savedXml() {
        const fs::path file = dir / "saved.xopp";
        SaveHandler saver;
        control->getDocument()->lock_shared();
        saver.prepareSave(control->getDocument(), file);
        control->getDocument()->unlock_shared();
        saver.saveTo(file);
        return plain(xoj::test::readXml(file));
    }

    /// @param result read before the job reports back: an autosave of an unchanged document is deleted then
    std::string runJob(Job* job, const std::function<std::string()>& result) {
        job->execute();
        std::string given = result();
        job->unref();
        pump();
        return given;
    }

    static std::string checksumOf(const std::function<void(cairo_t*)>& draw) {
        cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 850, 850);
        cairo_t* cr = cairo_create(surface);
        draw(cr);
        cairo_surface_flush(surface);
        gchar* sum = g_compute_checksum_for_data(
                G_CHECKSUM_SHA256, cairo_image_surface_get_data(surface),
                static_cast<gsize>(cairo_image_surface_get_stride(surface)) * cairo_image_surface_get_height(surface));
        std::string result = sum;
        g_free(sum);
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        return result;
    }

    /// A page drawn as the thumbnails, the layer previews and the picture exports do it
    std::string picture() {
        return checksumOf([this](cairo_t* cr) {
            std::shared_lock lock(*control->getDocument());
            DocumentView().drawPage(page, cr, true, xoj::view::BACKGROUND_WITHOUT_PDF);
        });
    }

    /// The pages of a PDF, which has the time in it
    static std::string picturesOf(const fs::path& pdf) {
        XojPdfDocument document;
        EXPECT_TRUE(document.load(pdf, "", nullptr));
        std::string result;
        for (size_t i = 0; i < document.getPageCount(); ++i) {
            result += checksumOf([&](cairo_t* cr) { document.getPage(i)->render(cr); }) + "\n";
        }
        return result;
    }

    void gesture(const std::vector<std::pair<double, double>>& points, GdkModifierType state = GdkModifierType(0)) {
        view->onButtonPressEvent(pos(points.front().first, points.front().second, state));
        for (const auto& [x, y]: points) {
            view->onMotionNotifyEvent(pos(x, y, state));
        }
        view->onButtonReleaseEvent(pos(points.back().first, points.back().second, state));
        pump();
    }

#ifdef ENABLE_PLUGINS
    std::string plugin(const std::string& body) {
        TestPlugin p(control.get(), "function run()\n" + body + "\nend");
        EXPECT_TRUE(p.call("run"));
        pump();
        std::string out;
        for (const std::string& line: p.output()) {
            out += line + "\n";
        }
        return out;
    }
#endif

    std::string copyToString() {
        ObjectOutputStream out(new BinObjectEncoding());
        out.writeString(PROJECT_STRING);
        xournal->getSelection()->serialize(out);
        GString* data = out.stealData();
        std::string result(data->str, data->len);
        g_string_free(data, true);
        return result;
    }

    void paste(const std::string& data) {
        ObjectInputStream in;
        ASSERT_TRUE(in.read(data.data(), data.size()));
        control->getClipboardController().clipboardPasteXournal(in);
        pump();
    }

    void drag(CursorSelectionType type, double fx, double fy, double dx, double dy) {
        EditSelection* s = xournal->getSelection();
        const auto r = s->getRect();
        const double x = r.x + fx * r.width, y = r.y + fy * r.height;
        s->mouseDown(type, x, y);
        s->mouseMove(x + dx / 2, y + dy / 2, false, false, false);
        s->mouseMove(x + dx, y + dy, false, false, false);
        s->mouseUp();
        pump();
    }

    /// Moves the selection to the same place on another page. In one step: the pointer is told relative to its page.
    void dragToPage(size_t n) {
        EditSelection* s = xournal->getSelection();
        XojPageView* const target = xournal->getViewFor(n);
        const auto r = s->getRect();
        const double x = r.x + r.width / 2, y = r.y + r.height / 2;
        const double dy = target->getPixelPosition().y - s->getView()->getPixelPosition().y;
        s->mouseDown(CURSOR_SELECTION_MOVE, x, y);
        s->mouseMove(x, y + dy, false, false, false);
        s->mouseUp();
        EXPECT_EQ(s->getView(), target);
        pump();
    }

    void undoAll() {
        while (control->getUndoRedoHandler()->canUndo()) {
            UndoRedoController::undo(control.get());
        }
        control->clearSelectionEndText();
        pump();
    }
    void redoAll() {
        while (control->getUndoRedoHandler()->canRedo()) {
            UndoRedoController::redo(control.get());
        }
        control->clearSelectionEndText();
        pump();
    }

    /// A command which is not about the selection
    struct Command {
        const char* name;
        std::function<std::string()> run;  ///< returns what it gives to the user or to a file, if anything
    };
    std::vector<Command> commands();

    /// A command on the selection of d, T and R
    struct SelectionCommand {
        const char* name;
        std::function<void()> run;
        const char* after;  ///< where()
    };
    std::vector<SelectionCommand> selectionCommands();

    fs::path dir;
};

auto SelectionCommandsGtk::commands() -> std::vector<Command> {
    auto* layers = control->getLayerController();
    const auto doing = [](auto what) {
        return [what]() -> std::string {
            what();
            pump();
            return "";
        };
    };
    const auto transform = [this](int degrees, xoj::PageChange::Fit fit, std::optional<xoj::PageSize> size) {
        xoj::PageChange change;
        change.degreesCW = degrees;
        change.fit = fit;
        change.size = size;
        control->getPageController().transformPages({1}, change);
    };
    std::vector<Command> all = {
            // Layers
            {"hide the layer", doing([=] { layers->setLayerVisible(2, false); })},
            {"hide another layer", doing([=] { layers->setLayerVisible(1, false); })},
            {"hide and show all layers", doing([=] {
                 layers->hideAllLayer();
                 layers->showAllLayer();
             })},
            {"merge the layer down", doing([=] { layers->mergeCurrentLayerDown(); })},
            {"delete the layer", doing([=] { layers->deleteCurrentLayer(); })},
            {"duplicate the layer", doing([=] { layers->copyCurrentLayer(); })},
            {"move the layer up", doing([=] { layers->moveCurrentLayer(true); })},
            {"move the layer to the bottom", doing([=] { layers->moveLayerTo(2, 1); })},
            {"new layer above", doing([=] { layers->addNewLayer(false); })},
            {"new layer below", doing([=] { layers->addNewLayer(true); })},
            {"rename the layer", doing([=] { layers->renameLayer(2, "other"); })},
            {"go to another layer", doing([=] { layers->switchToLay(layers->getCurrentPage(), 3); })},
            // Pages
            {"duplicate the page", doing([=, this] {
                 control->getPageController().duplicatePages(control->getPageController().selectedPages());
             })},
            {"delete the page", doing([=, this] {
                 control->getPageController().deletePages(control->getPageController().selectedPages());
             })},
            {"delete the other page", doing([=, this] { control->getPageController().deletePagesStayingPut({0}); })},
            {"move the page", doing([=, this] {
                 control->getPageController().movePagesTowardsBeginning(control->getPageController().selectedPages());
             })},
            {"new page", doing([=, this] { control->getPageBackgroundChangeController()->insertNewPage(1); })},
            {"turn the page", doing([=, this] { transform(90, xoj::PageChange::Fit::KEEP, {}); })},
            {"resize the page",
             doing([=, this] { transform(0, xoj::PageChange::Fit::SCALE, xoj::PageSize(400, 500)); })},
            {"page background", doing([=, this] {
                 control->getPageBackgroundChangeController()->changeBackground({control->getCurrentPage()},
                                                                                PageType("graph"));
             })},
            {"page background of all pages", doing([=, this] {
                 control->getPageBackgroundChangeController()->applyBackgroundToAllPages(PageType("graph"));
             })},
            {"page size", doing([=, this] {
                 control->getPageBackgroundChangeController()->changePageSize({control->getCurrentPage()},
                                                                              PaperSize(700, 900));
             })},
            {"page color", doing([=, this] {
                 control->getPageController().setBackgroundColor(control->getCurrentPage(), Color(0xffffee00U));
             })},
            {"go to the other page", doing([=, this] { showPage(0); })},
            // Reading
            {"save", [this] { return savedXml(); }},
            {"autosave",
             [this] {
                 return runJob(new AutosaveJob(control->getAutosave()),
                               [this] { return plain(xoj::test::readXml(dir / ".document.autosave.xopp")); });
             }},
            {"emergency save",
             [this] {
                 const fs::path file = Util::getConfigFile("emergencysave.xopp");
                 fs::remove(file);
                 setEmergencyDocument(control->getDocument());
                 emergencySave();
                 setEmergencyDocument(nullptr);
                 const std::string xml = plain(xoj::test::readXml(file));
                 fs::remove(file);
                 return xml;
             }},
            {"export as PDF",
             [this] {
                 xoj::test::startPdfExport(control.get(), dir / "out.pdf");
                 while (control->getExports().isRunning()) {
                     g_main_context_iteration(nullptr, TRUE);
                 }
                 pump();
                 return picturesOf(dir / "out.pdf");
             }},
            {"print", doing([=, this] {
                 control->print();
                 control->cancelPrintSession();
             })},
            {"thumbnail", [this] { return picture(); }},
            {"search",
             [this] {
                 size_t found = 0;
                 view->searchTextOnPage("hello", 1, &found, nullptr);
                 view->searchTextOnPage("", 1, nullptr, nullptr);
                 return std::to_string(found);
             }},
            // Drawing. The input ends the selection first, except where a gesture may be meant for it: those reach the
            // page with it open
            {"pen", doing([=, this] {
                 choose(TOOL_PEN);
                 gesture({{100, 600}, {200, 620}, {300, 600}});
             })},
            {"erase a stroke which is not selected", doing([=, this] {
                 choose(TOOL_ERASER);
                 control->getToolHandler()->setEraserType(ERASER_TYPE_DELETE_STROKE);
                 gesture({{100, 130}, {100, 150}});  // c, at 140
             })},
            {"erase a selected stroke", doing([=, this] {
                 choose(TOOL_ERASER);
                 control->getToolHandler()->setEraserType(ERASER_TYPE_DELETE_STROKE);
                 gesture({{100, 170}, {100, 190}});  // d, at 180
             })},
            {"vertical space", doing([=, this] {
                 choose(TOOL_VERTICAL_SPACE);
                 gesture({{50, 160}, {50, 200}});
             })},
            // Undo and redo
            {"undo and redo", doing([=, this] {
                 control->getPageBackgroundChangeController()->insertNewPage(2);
                 UndoRedoController::undo(control.get());
                 UndoRedoController::redo(control.get());
             })},
    };
#ifdef ENABLE_PLUGINS
    const auto lua = [&](const char* name, std::string body) {
        all.push_back({name, [this, body = std::move(body)] { return plugin(body); }});
    };
    lua("app.getStrokes of the layer",
        "for _, s in ipairs(app.getStrokes('layer')) do report(#s.x, s.x[1], s.y[1]) end");
    lua("app.getStrokes of the page", "for _, s in ipairs(app.getStrokes('page')) do report(#s.x, s.x[1], s.y[1]) end");
    lua("app.getStrokes of the document",
        "for _, s in ipairs(app.getStrokes('all')) do report(s.page, s.layer, #s.x, s.y[1]) end");
    lua("app.getTexts of the layer", "for _, t in ipairs(app.getTexts('layer')) do report(t.text, t.x, t.y) end");
    lua("app.addStrokes", "app.addStrokes{ strokes = { { x = {10, 50}, y = {10, 10} } } }");
    lua("app.addTexts", "app.addTexts{ texts = { { text = 'new', x = 10, y = 10 } } }");
    lua("app.setCurrentLayerName", "app.setCurrentLayerName('other')");
    lua("app.setPageSize", "app.setPageSize(700, 900)");
    lua("app.setLayerVisibility", "app.setLayerVisibility(false)");
#endif
    return all;
}

/// The document is the same after a command, whether something was selected or not: in the file while the selection is
/// still open, after it has ended, after undo and after redo
TEST_F(SelectionCommandsGtk, aSelectionMakesNoDifferenceToOtherCommands) {
    const size_t count = commands().size();
    for (size_t i = 0; i < count; ++i) {
        struct Outcome {
            std::string given, open, after, undone, redone;
        };
        const auto run = [&](bool selected) {
            prepare();
            if (selected) {
                EXPECT_EQ(select("dTR")->getElementsView().size(), 3U);
            }
            Outcome o;
            o.given = commands()[i].run();
            o.open = savedXml();
            control->clearSelectionEndText();
            pump();
            o.after = savedXml();
            undoAll();
            o.undone = savedXml();
            redoAll();
            o.redone = savedXml();
            return o;
        };
        const Command command = commands()[i];
        SCOPED_TRACE(command.name);
        const Outcome without = run(false);
        const Outcome with = run(true);
        EXPECT_EQ(with.given, without.given);
        EXPECT_EQ(with.after, without.after);
        EXPECT_EQ(with.open, with.after) << "ending the selection changes something";
        EXPECT_EQ(with.undone, without.undone);
        EXPECT_EQ(with.redone, with.after);
        EXPECT_EQ(without.redone, without.after);
    }
}

auto SelectionCommandsGtk::selectionCommands() -> std::vector<SelectionCommand> {
    const auto styled = [this](auto change) {
        return [this, change] {
            xoj::stylebar::StyleEdit edit;
            change(edit);
            control->getStyleBarController()->apply(edit);
        };
    };
    constexpr const char* SAME = " | ab, cdeTRWf, gh";
    using Order = EditSelection::OrderChange;
    return {
            {"nothing", [] {}, SAME},
            {"delete", [this] { control->deleteSelection(); }, " | ab, ceWf, gh"},
            {"cut", [this] { EXPECT_TRUE(control->cut()); }, " | ab, ceWf, gh"},
            {"copy", [this] { EXPECT_TRUE(control->copy()); }, SAME},
            {"copy and paste", [this] { paste(copyToString()); }, " | ab, cdeTRWfdTR, gh"},
            {"cut and paste on the other page",
             [this] {
                 const std::string data = copyToString();
                 control->deleteSelection();
                 showPage(0);
                 paste(data);
             },
             "dTR | ab, ceWf, gh"},
            {"duplicate", [this] { xournal->getSelection()->copySelection(); }, " | ab, cddTReTRWf, gh"},
            {"duplicate twice and move",
             [this] {
                 xournal->getSelection()->copySelection();
                 xournal->getSelection()->copySelection();
                 drag(CURSOR_SELECTION_MOVE, .5, .5, 30, 40);
             },
             " | ab, cddTRdTReTRWf, gh"},
            {"bring to front", [this] { control->reorderSelection(Order::BringToFront); }, " | ab, ceWfdTR, gh"},
            {"bring forward", [this] { control->reorderSelection(Order::BringForward); }, " | ab, ceWdTRf, gh"},
            {"send backward", [this] { control->reorderSelection(Order::SendBackward); }, " | ab, dTRceWf, gh"},
            {"send to back", [this] { control->reorderSelection(Order::SendToBack); }, " | ab, dTRceWf, gh"},
            {"back, front, back",
             [this] {
                 control->reorderSelection(Order::SendToBack);
                 control->reorderSelection(Order::BringToFront);
                 control->reorderSelection(Order::SendBackward);
             },
             " | ab, ceWdTRf, gh"},
            {"to the top layer", [this] { control->moveSelectionToLayer(2); }, " | ab, ceWf, gdhTR"},
            {"to the bottom layer", [this] { control->moveSelectionToLayer(0); }, " | adbTR, ceWf, gh"},
            {"to the top layer and back",
             [this] {
                 control->moveSelectionToLayer(2);
                 control->moveSelectionToLayer(1);
             },
             " | ab, cdeTRWf, gh"},
            {"to another layer and to the front",
             [this] {
                 control->moveSelectionToLayer(0);
                 control->reorderSelection(Order::BringToFront);
             },
             " | abdTR, ceWf, gh"},
            {"move", [this] { drag(CURSOR_SELECTION_MOVE, .5, .5, 40, 60); }, SAME},
            {"resize", [this] { drag(CURSOR_SELECTION_BOTTOM_RIGHT, 1, 1, 50, 40); }, SAME},
            {"turn", [this] { drag(CURSOR_SELECTION_ROTATE, 1.2, .5, 10, 60); }, SAME},
            {"move with the keyboard", [this] { xournal->getSelection()->moveSelection(7, 9, true); }, SAME},
            {"scale with the keyboard", [this] { xournal->getSelection()->scaleSelection(1.3); }, SAME},
            {"drag to the other page", [this] { dragToPage(0); }, "dTR | ab, ceWf, gh"},
            {"drag to the other page and back",
             [this] {
                 dragToPage(0);
                 dragToPage(1);
             },
             " | ab, cdeTRWf, gh"},
            {"drag over the other page and back in one go",
             [this] {
                 EditSelection* s = xournal->getSelection();
                 const auto r = s->getRect();
                 const double x = r.x + r.width / 2, y = r.y + r.height / 2;
                 const double up = xournal->getViewFor(0)->getPixelPosition().y - view->getPixelPosition().y;
                 s->mouseDown(CURSOR_SELECTION_MOVE, x, y);
                 s->mouseMove(x, y + up, false, false, false);
                 EXPECT_EQ(s->getView(), xournal->getViewFor(0));
                 s->mouseMove(x, y + 20, false, false, false);  // the pointer is told relative to the page it is on
                 s->mouseMove(x, y - up + 20, false, false, false);
                 s->mouseUp();
             },
             SAME},
            {"colour", [this] { control->getToolHandler()->setColor(Color(0xff00aa11U), true); }, SAME},
            {"size", [this] { control->getStyleController().setToolSize(TOOL_SIZE_VERY_THICK); }, SAME},
            {"fill", [this] { control->getStyleController().setFill(true); }, SAME},
            {"line style", [this] { control->getStyleController().setLineStyle("dash"); }, SAME},
            {"font", [this] { control->getStyleController().fontChanged(XojFont("Serif", 21)); }, SAME},
            {"link",
             [this] { xournal->getSelection()->setLink(std::make_shared<UrlTarget>("https://example.invalid/")); },
             SAME},
            {"style bar: width", styled([](auto& e) { e.width = 6.5; }), SAME},
            {"style bar: colour", styled([](auto& e) { e.color = Color(0xff00ff00U); }), SAME},
            {"style bar: text", styled([](auto& e) { e.fontSize = 19; }), SAME},
            {"style bar: order", styled([](auto& e) { e.order = xoj::stylebar::OrderChange::SendToBack; }),
             " | ab, dTRceWf, gh"},
            {"select all and to the back",
             [this] {
                 control->selectAllOnPage();
                 EXPECT_EQ(xournal->getSelection()->getElementsView().size(), 7U);
                 control->reorderSelection(Order::SendToBack);
             },
             SAME},
            {"select all and drag to the other page",
             [this] {
                 control->selectAllOnPage();
                 dragToPage(0);
             },
             "cdeTRWf | ab, , gh"},
            {"add one with Shift",
             [this] {
                 choose(TOOL_SELECT_OBJECT);
                 gesture({{100, 140}}, GDK_SHIFT_MASK);  // c
                 EXPECT_EQ(xournal->getSelection()->getElementsView().size(), 4U);
                 control->reorderSelection(Order::BringToFront);
             },
             " | ab, eWfcdTR, gh"},
            {"Shift on one which is selected",
             [this] {
                 choose(TOOL_SELECT_OBJECT);
                 gesture({{100, 180}}, GDK_SHIFT_MASK);  // d
                 EXPECT_EQ(xournal->getSelection()->getElementsView().size(), 3U);
             },
             SAME},
            {"add with Shift and a rectangle around all",
             [this] {
                 choose(TOOL_SELECT_RECT);
                 gesture({{5, 5}, {300, 300}, {590, 600}}, GDK_SHIFT_MASK);
                 EXPECT_EQ(xournal->getSelection()->getElementsView().size(), 7U);
                 control->deleteSelection();
             },
             " | ab, , gh"},
            {"Shift and a rectangle around selected ones only",
             [this] {
                 choose(TOOL_SELECT_RECT);
                 gesture({{60, 165}, {120, 180}, {200, 195}}, GDK_SHIFT_MASK);  // d
                 EXPECT_EQ(xournal->getSelection()->getElementsView().size(), 3U);
             },
             SAME},
#ifdef ENABLE_PLUGINS
            {"app.addToSelection with one more and a selected one",
             [this] {
                 plugin("local all = app.getStrokes('layer')\n"
                        "app.addToSelection({ all[1].ref, all[2].ref })");
                 EXPECT_EQ(xournal->getSelection()->getElementsView().size(), 4U);
                 control->reorderSelection(Order::BringToFront);
             },
             " | ab, eWfcdTR, gh"},
            {"app.clearSelection", [this] { plugin("app.clearSelection()"); }, SAME},
#endif
            {"undo with the selection open",
             [this] {
                 drag(CURSOR_SELECTION_MOVE, .5, .5, 40, 60);
                 control->reorderSelection(Order::BringToFront);
                 UndoRedoController::undo(control.get());
                 ASSERT_NE(xournal->getSelection(), nullptr);
                 EXPECT_EQ(xournal->getSelection()->getElementsView().size(), 3U);
                 drag(CURSOR_SELECTION_MOVE, .5, .5, 10, 10);
             },
             SAME},
    };
}

TEST_F(SelectionCommandsGtk, theElementsLieWhereACommandOnTheSelectionPutsThem) {
    const size_t count = selectionCommands().size();
    for (size_t i = 0; i < count; ++i) {
        const SelectionCommand command = selectionCommands()[i];
        SCOPED_TRACE(command.name);
        prepare();
        const std::string before = savedXml();
        select("dTR");
        EXPECT_EQ(savedXml(), before) << "selecting changes nothing";
        command.run();
        pump();
        EXPECT_EQ(where(), command.after) << "with the selection open";
        const std::string open = savedXml();
        control->clearSelectionEndText();
        pump();
        EXPECT_EQ(where(), command.after);
        const std::string after = savedXml();
        EXPECT_EQ(open, after) << "ending the selection changes something";
        undoAll();
        EXPECT_EQ(savedXml(), before) << "undone";
        redoAll();
        EXPECT_EQ(savedXml(), after) << "redone";
    }
}

}  // namespace

TEST_F(SelectionCommandsGtk, forwardAndBackwardMoveTheSelectionByOneElement) {
    using Order = EditSelection::OrderChange;
    struct Case {
        const char* selected;
        Order change;
        const char* layer;
    };
    const Case cases[] = {
            {"cd", Order::BringForward, "ecdTRWf"},
            {"cT", Order::BringForward, "deRcTWf"},  // with a gap: together, above what was above the upper one
            {"cf", Order::BringForward, "deTRWcf"},  // on top already: together there
            {"TW", Order::SendBackward, "cdTWeRf"},
            {"cT", Order::SendBackward, "cTdeRWf"},  // at the bottom already: together there
    };
    for (const Case& c: cases) {
        SCOPED_TRACE(std::string(c.selected) + (c.change == Order::BringForward ? " forward" : " backward"));
        prepare();
        const std::string before = where();
        select(c.selected);
        control->reorderSelection(c.change);
        control->clearSelection();
        pump();
        const std::string after = where();
        EXPECT_NE(after.find(std::string(", ") + c.layer + ", "), std::string::npos) << after;
        control->getUndoRedoHandler()->undo();
        pump();
        EXPECT_EQ(where(), before);
        control->getUndoRedoHandler()->redo();
        pump();
        EXPECT_EQ(where(), after);
    }
}
