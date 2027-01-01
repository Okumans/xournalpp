/*
 * Xournal++
 *
 * Every kind of element on every path through the program: what becomes of it, and of an attribute which this version
 * does not know (object groups will be such an attribute, `group`, for the versions of today). The table holds today's
 * behaviour. A new kind of element, or a new path, has cells which are missing, and the tests say so.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <array>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../../unit_tests/control/AllElementKinds.h"
#include "../LatexControllerTestPeer.h"
#include "control/SearchControl.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/edit/DocumentEditor.h"
#include "control/edit/Transaction.h"
#include "control/exportformat/PdfExportFormat.h"
#include "control/exportformat/PngExportFormat.h"
#include "control/exportformat/SvgExportFormat.h"
#include "control/jobs/ExportParameters.h"
#include "control/jobs/ProgressListener.h"
#include "control/layer/LayerController.h"
#include "control/xojfile/LegacyXoppExportHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/LinkTarget.h"
#include "model/Shape.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/kinds/ElementKind.h"

#include "PlainPagesFixture.h"
#include "TempDir.h"

namespace {

using xoj::test::MOVED;

enum Out : uint8_t {
    MISSING,  ///< nobody has said what happens: fails
    KEEPS,    ///< it is still there (or has become what the path makes of it), with the unknown attribute
    LOSES,    ///< it is there, the unknown attribute is not: present state
    CUT,      ///< cut into pieces, which all have the unknown attribute
    GONE,     ///< removed
    SAME,     ///< the path leaves it as it is
    FOUND,    ///< the search finds its words
    NONE,     ///< the search finds nothing
    DRAWN,    ///< PDF, SVG and PNG show it (they hold no attributes)
    NA        ///< the path is not there for this kind
};
const char* toString(Out o) {
    constexpr const char* NAMES[] = {"MISSING", "KEEPS", "LOSES", "CUT",   "GONE",
                                     "SAME",    "FOUND", "NONE",  "DRAWN", "NA"};
    return NAMES[o];
}

/// One column: the first element of allElementKinds() which is of this kind
struct Column {
    const char* name;
    const char* kind;  ///< ElementKind::id()
    bool openShape;    ///< a line or arrow, for "shape"
    const char* word;  ///< what the search looks for
};
constexpr std::array COLUMNS = {
        Column{"stroke", "stroke", false, "a"},  Column{"text", "text", false, "Hello"},
        Column{"image", "image", false, "a"},    Column{"formula", "formula", false, "x^2"},
        Column{"link", "link", false, "old"},    Column{"shape", "shape", false, "label"},
        Column{"connector", "shape", true, "a"},
};

bool isOpenShape(const Element& e) {
    const auto* s = dynamic_cast<const Shape*>(&e);
    return s && !s->isClosed();
}

/// The attribute which this version does not know
const xoj::Extras::List NEW_ATTRIBUTE = {{"group", "9f3c0a17d2b84e61"}};

void giveUnknown(Element& e) {
    e.setExtras(xoj::Extras(NEW_ATTRIBUTE));
    if (auto* shape = dynamic_cast<Shape*>(&e); shape && shape->getLabel()) {
        auto label = shape->getLabel()->cloneText();
        label->setExtras(xoj::Extras(NEW_ATTRIBUTE));
        shape->setLabel(std::move(label));
    }
}

bool hasUnknown(const Element& e) {
    const auto* shape = dynamic_cast<const Shape*>(&e);
    return e.getExtras().get() == NEW_ATTRIBUTE &&
           (!shape || !shape->getLabel() || shape->getLabel()->getExtras().get() == NEW_ATTRIBUTE);
}

/// What has become of what was made of the element
Out keptBy(const std::vector<const Element*>& made) {
    if (made.empty()) {
        return GONE;
    }
    return std::all_of(made.begin(), made.end(), [](const Element* e) { return hasUnknown(*e); }) ? KEEPS : LOSES;
}

class ElementPathsGtk: public ::testing::Test, protected xoj::test::PlainPagesFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUpPages();
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    /// The element of the column, alone on fresh pages
    Element* prepare(const Column& column) {
        freshPages();
        for (auto& e: xoj::test::allElementKinds()) {
            if (xoj::kinds::kindOf(*e).id() == column.kind && isOpenShape(*e) == column.openShape) {
                giveUnknown(*e);
                return put(std::move(e));
            }
        }
        ADD_FAILURE() << "allElementKinds() has no " << column.name;
        return nullptr;
    }

    std::vector<const Element*> here(size_t layer = 0) const { return elementsOf(page, layer); }
    std::vector<const Element*> onPage(size_t number) const { return elementsOf(document()->getPage(number)); }

    // ---- Files

    template <class Handler>
    Out throughFile() {
        xoj::test::TempDir dir;
        Handler saver;
        {
            std::shared_lock lock(*document());
            saver.prepareSave(document(), dir / "out.xopp");
        }
        saver.saveTo(dir / "out.xopp");
        EXPECT_EQ(saver.getErrorMessage(), "");
        std::vector<std::string> messages;
        auto loaded = LoadHandler(&messages).loadDocument(dir / "out.xopp");
        EXPECT_TRUE(messages.empty()) << messages.front();
        std::vector<const Element*> made;
        for (const Element* e: loaded->getPage(0)->getLayersView()[0]->getElementsView()) {
            made.push_back(e);
        }
        return keptBy(made);
    }
    Out saveAndLoad(Element&, const Column&) { return throughFile<SaveHandler>(); }
    Out olderXopp(Element&, const Column&) { return throughFile<LegacyXoppExportHandler>(); }
    Out xoj(Element&, const Column&) { return throughFile<XojExportHandler>(); }

    /// The page written as PDF, SVG and PNG
    std::array<std::string, 3> pictures() {
        static const std::array<std::shared_ptr<const xoj::exporting::ExportFormat>, 3> formats = {
                std::make_shared<xoj::exporting::PdfExportFormat>(),
                std::make_shared<xoj::exporting::SvgExportFormat>(),
                std::make_shared<xoj::exporting::PngExportFormat>()};
        std::array<std::string, 3> written;
        for (size_t i = 0; i < formats.size(); ++i) {
            xoj::test::TempDir dir;
            ExportParameters parameters{};
            parameters.backgroundType = EXPORT_BACKGROUND_NONE;
            parameters.qualityParameter = {EXPORT_QUALITY_DPI, 72};
            parameters.pageRanges = {{0, 0}};
            parameters.format = formats[i];
            const fs::path target = dir.path() / ("out." + std::string(formats[i]->getId()));
            DummyProgressListener progress;
            EXPECT_EQ(formats[i]->run(control.get(), OutputSource::headless(*document()), target, parameters, progress),
                      "");
            for (const auto& file: fs::directory_iterator(dir.path())) {
                std::ifstream in(file.path(), std::ios::binary);
                written[i].assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            EXPECT_FALSE(written[i].empty()) << formats[i]->getId();
        }
        return written;
    }
    Out exportPictures(Element& e, const Column&) {
        const auto with = pictures();
        const auto copy = e.clone();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->removeElement(write, &e); });
        const auto empty = pictures();
        // A PDF has the time in it, so longer and not only different
        const bool drawn = with[0].size() > empty[0].size() && with[1].size() > empty[1].size() && with[2] != empty[2];
        return drawn ? DRAWN : SAME;
    }

    Out search(Element&, const Column& column) {
        SearchControl search(page, document());
        size_t found = 0;
        search.search(column.word, 1, &found, nullptr);
        return found > 0 ? FOUND : NONE;
    }

    // ---- Copies

    Out clone(Element& e, const Column&) {
        const auto copy = e.clone();
        return keptBy({copy.get()});
    }
    Out duplicatePage(Element&, const Column&) {
        control->getPageController().duplicatePages({0});
        pump();
        return keptBy(onPage(1));
    }
    Out duplicateLayer(Element&, const Column&) {
        control->getLayerController()->copyCurrentLayer();
        pump();
        return keptBy(here(1));
    }
    Out copyAndPaste(Element& e, const Column&) {
        select({&e});
        const std::string bytes = bytesOfSelection();
        control->clearSelectionEndText();
        pasteBytes(bytes);
        control->clearSelectionEndText();
        auto made = here();
        std::erase(made, &e);
        return keptBy(made);
    }
    Out dragACopy(Element& e, const Column&) {
        select({&e})->copySelection();
        drag(MOVED);
        control->clearSelectionEndText();
        pump();
        const auto made = here();
        EXPECT_EQ(made.size(), 2U);
        return keptBy(made);
    }

    // ---- The eraser

    Out erase(Element& e, EraserType type) {
        const std::string before = savedXml();
        const auto box = e.getBoundingBox();
        choose(TOOL_ERASER);
        control->getToolHandler()->setEraserType(type);
        // Across the middle of the box, in steps smaller than the eraser
        const double y = box.y + box.height / 2;
        view->onButtonPressEvent(pos(box.x - 10, y));
        for (double x = box.x - 10; x <= box.x + box.width + 10; x += 2) {
            view->onMotionNotifyEvent(pos(x, y));
        }
        view->onButtonReleaseEvent(pos(box.x + box.width + 10, y));
        pump();

        const auto left = here();
        Out out = keptBy(left);
        if (savedXml() == before) {
            return SAME;
        }
        if (out == KEEPS) {
            out = CUT;
        }
        while (control->getUndoRedoHandler()->canUndo()) {
            UndoRedoController::undo(control.get());
        }
        pump();
        EXPECT_EQ(savedXml(), before) << "undo of the eraser";
        return out;
    }
    Out eraser(Element& e, const Column&) { return erase(e, ERASER_TYPE_DEFAULT); }
    Out strokeEraser(Element& e, const Column&) { return erase(e, ERASER_TYPE_DELETE_STROKE); }

    // ---- The selection

    /// The element after `change`: SAME if its box is where it was
    Out changed(Element& e, const std::function<void()>& change) {
        const auto before = e.getBoundingBox();
        change();
        const auto made = here();
        if (made.size() != 1) {
            return GONE;
        }
        const auto after = made.front()->getBoundingBox();
        const bool same = std::abs(before.x - after.x) < .01 && std::abs(before.y - after.y) < .01 &&
                          std::abs(before.width - after.width) < .01 && std::abs(before.height - after.height) < .01;
        return same ? SAME : keptBy(made);
    }
    Out dragged(Element& e, const xoj::test::DragOfSelection& how) {
        return changed(e, [&] {
            select({&e});
            drag(how);
            control->clearSelectionEndText();
            pump();
        });
    }
    Out move(Element& e, const Column&) { return dragged(e, MOVED); }
    Out scale(Element& e, const Column&) { return dragged(e, xoj::test::SCALED); }
    Out turn(Element& e, const Column&) { return dragged(e, xoj::test::TURNED); }
    Out mirror(Element& e, const Column&) { return dragged(e, xoj::test::MIRRORED); }
    Out scaleWithPage(Element& e, const Column&) {
        return changed(e, [&] {
            xoj::PageChange change;
            change.factor = 1.5;
            change.fit = xoj::PageChange::Fit::SCALE;
            control->getPageController().transformPages({0}, change);
            pump();
            page = document()->getPage(0);
        });
    }
    Out link(Element& e, const Column&) {
        const auto target = std::make_shared<UrlTarget>("https://example.invalid/other");
        select({&e})->setLink(target);
        control->clearSelectionEndText();
        pump();
        const auto made = here();
        EXPECT_TRUE(made.size() == 1 && made.front()->getLink() &&
                    made.front()->getLink()->toClipboardText() == target->toClipboardText());
        return keptBy(made);
    }
    Out undo(Element& e, const Column&) {
        const std::string before = savedXml();
        select({&e});
        drag(MOVED);
        control->clearSelectionEndText();
        UndoRedoController::undo(control.get());
        pump();
        EXPECT_EQ(savedXml(), before) << "undo of a move";
        select(here());
        control->deleteSelection();
        pump();
        EXPECT_TRUE(here().empty());
        UndoRedoController::undo(control.get());
        pump();
        EXPECT_EQ(savedXml(), before) << "undo of a deletion";
        return keptBy(here());
    }

    // ---- Layers and pages

    Out mergeLayers(Element& e, const Column&) {
        control->getLayerController()->addNewLayer(false);
        // The element goes to the upper layer, which is in use
        auto copy = e.clone();
        edit([&](const DocumentWrite& write) {
            page->getLayers()[0]->removeElement(write, &e);
            page->getLayers()[1]->addElement(write, std::move(copy));
        });
        page->firePageChanged();
        control->getLayerController()->mergeCurrentLayerDown();
        pump();
        EXPECT_EQ(page->getLayerCount(), 1U);
        return keptBy(here());
    }
    Out toLayer(Element& e, const Column&) {
        control->getLayerController()->addNewLayer(false);
        control->getLayerController()->switchToLay(page, 1);
        select({&e});
        control->moveSelectionToLayer(1);
        control->clearSelectionEndText();
        pump();
        EXPECT_TRUE(here(0).empty());
        return keptBy(here(1));
    }
    Out toPage(Element& e, const Column&) {
        const double down = (xournal->getViewFor(1)->getPixelPosition().y - view->getPixelPosition().y) /
                            control->getZoomControl()->getZoom();
        select({&e});
        drag({CURSOR_SELECTION_MOVE, 0, 0, 0, down, 0});
        control->clearSelectionEndText();
        pump();
        EXPECT_TRUE(onPage(0).empty());
        return keptBy(onPage(1));
    }

    // ---- As a script does: e:move and e:moveTo are these calls of a Transaction

    void asAScript(const std::function<void(xoj::edit::Transaction&)>& change) {
        const auto result = control->getDocumentEditor().edit("Script", [&](xoj::edit::Transaction& t) {
            change(t);
            return true;
        });
        EXPECT_EQ(result, xoj::edit::EditResult::DONE);
        pump();
    }
    Out luaMove(Element& e, const Column&) {
        const ElementId id = e.getElementId();
        return changed(e, [&] { asAScript([&](auto& t) { t.change(id)->move(10, 10); }); });
    }
    Out luaToLayer(Element& e, const Column&) {
        control->getLayerController()->addNewLayer(false);
        const ElementId id = e.getElementId();
        const LayerId target = page->getLayers()[1]->getId();
        asAScript([&](auto& t) { EXPECT_TRUE(t.move(id, target)); });
        EXPECT_TRUE(here(0).empty());
        return keptBy(here(1));
    }
    Out luaToPage(Element& e, const Column&) {
        const ElementId id = e.getElementId();
        const LayerId target = document()->getPage(1)->getLayers()[0]->getId();
        asAScript([&](auto& t) { EXPECT_TRUE(t.move(id, target)); });
        EXPECT_TRUE(here().empty());
        return keptBy(onPage(1));
    }

    // ---- The LaTeX dialog, accepted

    Out replaceByFormula(Element& e) {
        LatexControllerTestPeer::replace(control.get(), page, &e);
        control->clearSelectionEndText();
        pump();
        const auto made = here();
        EXPECT_TRUE(made.size() == 1 && made.front()->getType() == ELEMENT_TEXIMAGE);
        return keptBy(made);
    }
    Out editFormula(Element& e, const Column&) { return e.getType() == ELEMENT_TEXIMAGE ? replaceByFormula(e) : NA; }
    Out textToFormula(Element& e, const Column&) { return e.getType() == ELEMENT_TEXT ? replaceByFormula(e) : NA; }

    // ---- Saving while the element is not simply on its layer

    Out saveWhileSelected(Element& e, const Column&) {
        select({&e});
        drag(MOVED);
        return throughFile<SaveHandler>();  // still selected
    }
    Out saveWhileHeld(Element& e, const Column&) {
        const auto box = e.getBoundingBox();
        choose(TOOL_VERTICAL_SPACE);
        view->onButtonPressEvent(pos(20, box.y - 20));
        view->onMotionNotifyEvent(pos(20, box.y + 20));
        EXPECT_TRUE(here().empty()) << "the vertical space tool holds it";
        const Out out = throughFile<SaveHandler>();
        view->onButtonReleaseEvent(pos(20, box.y + 20));
        pump();
        return out;
    }

public:
    struct Path {
        const char* name;
        Out (ElementPathsGtk::*run)(Element&, const Column&);
        std::array<Out, COLUMNS.size()> expected;  ///< what is left out is MISSING
    };

    static const std::vector<Path>& table();
};

const std::vector<ElementPathsGtk::Path>& ElementPathsGtk::table() {
    constexpr Out K = KEEPS;
    // clang-format off
    static const std::vector<Path> TABLE = {
            // path                                               stroke  text    image   formula link    shape   connector
            {"save and load", &ElementPathsGtk::saveAndLoad,     {K,      K,      K,      K,      K,      K,      K}},
            {"clone", &ElementPathsGtk::clone,                   {K,      K,      K,      K,      K,      K,      K}},
            {"duplicate page", &ElementPathsGtk::duplicatePage,  {K,      K,      K,      K,      K,      K,      K}},
            {"duplicate layer", &ElementPathsGtk::duplicateLayer,{K,      K,      K,      K,      K,      K,      K}},
            {"copy and paste", &ElementPathsGtk::copyAndPaste,   {K,      K,      K,      K,      K,      K,      K}},
            {"drag a copy", &ElementPathsGtk::dragACopy,         {K,      K,      K,      K,      K,      K,      K}},
            {".xopp for older", &ElementPathsGtk::olderXopp,     {K,      K,      K,      K,      K,      K,      K}},
            // Present state: .xoj leaves out what this version does not know
            {".xoj", &ElementPathsGtk::xoj,                      {LOSES,  LOSES,  LOSES,  LOSES,  LOSES,  LOSES,  LOSES}},
            {"PDF, SVG, PNG", &ElementPathsGtk::exportPictures,  {DRAWN,  DRAWN,  DRAWN,  DRAWN,  DRAWN,  DRAWN,  DRAWN}},
            {"search", &ElementPathsGtk::search,                 {NONE,   FOUND,  NONE,   NONE,   NONE,   FOUND,  NONE}},
            {"eraser", &ElementPathsGtk::eraser,                 {CUT,    SAME,   SAME,   SAME,   SAME,   GONE,   GONE}},
            {"stroke eraser", &ElementPathsGtk::strokeEraser,    {GONE,   SAME,   SAME,   SAME,   SAME,   GONE,   GONE}},
            {"move", &ElementPathsGtk::move,                     {K,      K,      K,      K,      K,      K,      K}},
            {"scale", &ElementPathsGtk::scale,                   {K,      K,      K,      K,      K,      K,      K}},
            {"turn", &ElementPathsGtk::turn,                     {K,      K,      K,      K,      K,      K,      K}},
            {"mirror", &ElementPathsGtk::mirror,                 {K,      K,      K,      K,      K,      K,      K}},
            {"scale with page", &ElementPathsGtk::scaleWithPage, {K,      K,      K,      K,      K,      K,      K}},
            {"link", &ElementPathsGtk::link,                     {K,      K,      K,      K,      K,      K,      K}},
            {"undo", &ElementPathsGtk::undo,                     {K,      K,      K,      K,      K,      K,      K}},
            {"merge layers", &ElementPathsGtk::mergeLayers,      {K,      K,      K,      K,      K,      K,      K}},
            {"to layer", &ElementPathsGtk::toLayer,              {K,      K,      K,      K,      K,      K,      K}},
            {"to page", &ElementPathsGtk::toPage,                {K,      K,      K,      K,      K,      K,      K}},
            {"Lua: move", &ElementPathsGtk::luaMove,             {K,      K,      K,      K,      K,      K,      K}},
            {"Lua: to layer", &ElementPathsGtk::luaToLayer,      {K,      K,      K,      K,      K,      K,      K}},
            {"Lua: to page", &ElementPathsGtk::luaToPage,        {K,      K,      K,      K,      K,      K,      K}},
            {"edit formula", &ElementPathsGtk::editFormula,      {NA,     NA,     NA,     K,      NA,     NA,     NA}},
            {"text to formula", &ElementPathsGtk::textToFormula, {NA,     K,      NA,     NA,     NA,     NA,     NA}},
            {"save, selected", &ElementPathsGtk::saveWhileSelected,
                                                                 {K,      K,      K,      K,      K,      K,      K}},
            {"save, held", &ElementPathsGtk::saveWhileHeld,      {K,      K,      K,      K,      K,      K,      K}},
    };
    // clang-format on
    return TABLE;
}

}  // namespace

/// The one place which fails for a kind or a path which is new. Needs no window
TEST(ElementPathsTable, noCellIsMissing) {
    std::set<std::string> kinds;
    for (const auto* kind: xoj::kinds::allKinds()) {
        kinds.emplace(kind->id());
    }
    for (const Column& column: COLUMNS) {
        kinds.erase(column.kind);
    }
    for (const auto& kind: kinds) {
        ADD_FAILURE() << "No column for the kind \"" << kind << "\": add it to COLUMNS and to each line of the table";
    }
    for (const auto& element: xoj::test::allElementKinds()) {
        EXPECT_TRUE(std::any_of(COLUMNS.begin(), COLUMNS.end(), [&](const Column& c) {
            return xoj::kinds::kindOf(*element).id() == c.kind && isOpenShape(*element) == c.openShape;
        })) << xoj::kinds::kindOf(*element).id();
    }
    for (const auto& path: ElementPathsGtk::table()) {
        for (size_t i = 0; i < COLUMNS.size(); ++i) {
            EXPECT_NE(path.expected[i], MISSING) << "\"" << path.name << "\" for " << COLUMNS[i].name;
        }
    }
}

TEST_F(ElementPathsGtk, everyKindOnEveryPath) {
    for (const Path& path: table()) {
        for (size_t i = 0; i < COLUMNS.size(); ++i) {
            SCOPED_TRACE(std::string("\"") + path.name + "\" for " + COLUMNS[i].name);
            Element* e = prepare(COLUMNS[i]);
            ASSERT_NE(e, nullptr);
            try {
                const Out out = (this->*path.run)(*e, COLUMNS[i]);
                EXPECT_STREQ(toString(out), toString(path.expected[i]));
            } catch (const std::exception& error) {
                ADD_FAILURE() << error.what();  // else the line and column are not named
            }
        }
    }
}
