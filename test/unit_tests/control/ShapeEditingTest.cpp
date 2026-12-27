/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Shapes through selection styling, clipboard ids, undo and the eraser
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>  // for sort, unique
#include <memory>     // for unique_ptr, make_unique, make_shared
#include <mutex>      // for unique_lock
#include <set>        // for set
#include <string>     // for string
#include <utility>    // for move
#include <vector>     // for vector

#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/ToolEnums.h"
#include "control/ToolHandler.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelectionContents.h"
#include "control/tools/EraseHandler.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/GladeSearchpath.h"
#include "gui/LegacyRedrawable.h"
#include "model/Document.h"
#include "model/Element.h"
#include "model/Layer.h"
#include "model/PageRef.h"
#include "model/Point.h"
#include "model/Shape.h"
#include "model/ShapeIds.h"
#include "model/Stroke.h"
#include "model/StrokeStyle.h"
#include "model/XojPage.h"
#include "undo/UndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "util/Color.h"
#include "util/PathUtil.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
class NullRedrawable: public LegacyRedrawable {
public:
    void repaintArea(double, double, double, double) const override {}
    void repaintPage() const override {}
    void rerenderPage(bool = false) override {}
    void rerenderRect(double, double, double, double) override {}
    auto getCanvasColor(CanvasRole) -> GdkRGBA override { return GdkRGBA{0, 0, 0, 1}; }
    void deleteViewBuffer() override {}
};
#pragma GCC diagnostic pop

class StubToolListener: public ToolListener {
public:
    void toolColorChanged() override {}
    void changeColorOfSelection() override {}
    void toolSizeChanged() override {}
    void toolFillChanged() override {}
    void toolLineStyleChanged() override {}
    void eraserTypeChanged() override {}
    void toolChanged() override {}
    void toolShapeSettingsChanged() override {}
};

class ShapeEditing: public ::testing::Test {
protected:
    void SetUp() override {
        GladeSearchpath paths;
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        control = std::make_unique<Control>(nullptr, &paths);
        page = std::make_shared<XojPage>(595.0, 842.0);
        layer = page->getSelectedLayer();
    }

    std::unique_ptr<Shape> makeRect() {
        return Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0x000000U), ShapeStyle{});
    }

    std::unique_ptr<Stroke> makeStroke() {
        auto s = std::make_unique<Stroke>();
        s->setToolType(StrokeTool::PEN);
        s->setWidth(1.41);
        s->setColor(Color(0x000000U));
        s->addPoint(Point(10, 10));
        s->addPoint(Point(60, 40));
        return s;
    }

    /// Both elements are put on the layer and in a selection
    std::unique_ptr<EditSelectionContents> select(std::unique_ptr<Element> a, std::unique_ptr<Element> b) {
        auto contents = std::make_unique<EditSelectionContents>(xoj::util::Rectangle<double>{0, 0, 200, 200},
                                                                xoj::util::Rectangle<double>{0, 0, 200, 200}, page,
                                                                layer, nullptr);
        contents->setElements({{a.get(), 0}, {b.get(), 1}});
        layer->addElement(xoj::test::writeTo(*layer), std::move(a));
        layer->addElement(xoj::test::writeTo(*layer), std::move(b));
        return contents;
    }

    std::unique_ptr<Control> control;
    PageRef page;
    Layer* layer = nullptr;
};

}  // namespace

TEST_F(ShapeEditing, MixedSelectionColourOneUndo) {
    auto stroke = makeStroke();
    auto shape = makeRect();
    Stroke* s = stroke.get();
    Shape* sh = shape.get();
    auto contents = select(std::move(stroke), std::move(shape));

    auto undo = contents->setColor(Color(0xff0000U));
    ASSERT_TRUE(undo);
    EXPECT_EQ(s->getColor(), Color(0xff0000U));
    EXPECT_EQ(sh->getColor(), Color(0xff0000U));

    EXPECT_TRUE(undo->undo(control.get()));
    EXPECT_EQ(s->getColor(), Color(0x000000U));
    EXPECT_EQ(sh->getColor(), Color(0x000000U));
    EXPECT_TRUE(undo->redo(control.get()));
    EXPECT_EQ(sh->getColor(), Color(0xff0000U));
}

TEST_F(ShapeEditing, MixedSelectionSizeAndLineStyleOneUndo) {
    auto stroke = makeStroke();
    auto shape = makeRect();
    Stroke* s = stroke.get();
    Shape* sh = shape.get();
    const double shapeWidthBefore = sh->getStyle().width;
    auto contents = select(std::move(stroke), std::move(shape));

    const double shapeThick = control->getToolHandler()->getTool(TOOL_SHAPE).getThickness(TOOL_SIZE_THICK);
    ASSERT_NE(shapeThick, shapeWidthBefore);

    auto sizeUndo = contents->setSize(7.0, 8.0, 9.0, shapeThick);
    ASSERT_TRUE(sizeUndo);
    EXPECT_DOUBLE_EQ(s->getWidth(), 7.0);
    EXPECT_DOUBLE_EQ(sh->getStyle().width, shapeThick);
    EXPECT_TRUE(sizeUndo->undo(control.get()));
    EXPECT_DOUBLE_EQ(s->getWidth(), 1.41);
    EXPECT_DOUBLE_EQ(sh->getStyle().width, shapeWidthBefore);
    EXPECT_TRUE(sizeUndo->redo(control.get()));
    EXPECT_DOUBLE_EQ(sh->getStyle().width, shapeThick);

    const LineStyle dashed = StrokeStyle::parseStyle("dash");
    auto styleUndo = contents->setLineStyle(dashed);
    ASSERT_TRUE(styleUndo);
    EXPECT_EQ(s->getLineStyle(), dashed);
    EXPECT_EQ(sh->getStyle().lineStyle, dashed);
    EXPECT_TRUE(styleUndo->undo(control.get()));
    EXPECT_EQ(s->getLineStyle(), LineStyle());
    EXPECT_EQ(sh->getStyle().lineStyle, LineStyle());
}

TEST_F(ShapeEditing, FillOnShape) {
    auto shape = makeRect();
    Shape* sh = shape.get();
    auto contents = select(std::move(shape), makeStroke());

    auto undo = contents->setFill(128, 64, 128);
    ASSERT_TRUE(undo);
    ASSERT_TRUE(sh->getStyle().fill.has_value());
    EXPECT_EQ(sh->getStyle().fill->alpha, 128);
    EXPECT_TRUE(undo->undo(control.get()));
    EXPECT_FALSE(sh->getStyle().fill.has_value());
    EXPECT_TRUE(undo->redo(control.get()));
    EXPECT_EQ(sh->getStyle().fill->alpha, 128);

    // disabling the fill
    auto off = contents->setFill(-1, -1, -1);
    ASSERT_TRUE(off);
    EXPECT_FALSE(sh->getStyle().fill.has_value());
    EXPECT_TRUE(off->undo(control.get()));
    EXPECT_EQ(sh->getStyle().fill->alpha, 128);
}

TEST_F(ShapeEditing, PasteTwiceGivesDistinctIds) {
    auto original = makeRect();
    const ShapeId originalId = original->getId();

    std::string bytes;
    {
        ObjectOutputStream out(new BinObjectEncoding);
        original->serialize(out);
        GString* data = out.stealData();
        bytes.assign(data->str, data->len);
        g_string_free(data, true);
    }

    auto paste = [&]() {
        ObjectInputStream in;
        EXPECT_TRUE(in.read(bytes.data(), bytes.size()));
        EXPECT_EQ(in.getNextObjectName(), "Shape");
        auto s = std::make_unique<Shape>();
        s->readSerialized(in);
        // The clipboard keeps the id, as a file does
        EXPECT_EQ(s->getId(), originalId);
        std::vector<Element*> pasted{s.get()};
        xoj::shape::remapIds(pasted);
        return s;
    };
    auto first = paste();
    auto second = paste();

    EXPECT_NE(first->getId(), 0U);
    EXPECT_NE(second->getId(), 0U);
    EXPECT_NE(first->getId(), originalId);
    EXPECT_NE(second->getId(), originalId);
    EXPECT_NE(first->getId(), second->getId());

    // Three shapes in a saved file keep three distinct ids
    layer->addElement(xoj::test::writeTo(*layer), std::move(original));
    layer->addElement(xoj::test::writeTo(*layer), std::move(first));
    layer->addElement(xoj::test::writeTo(*layer), std::move(second));
    Document doc(nullptr);
    doc.addPage(xoj::test::writeTo(doc), page);
    SaveHandler saver;
    auto path = Util::getTmpDirSubfolder() / "shape-editing-paste.xopp";
    saver.prepareSave(&doc, path);
    saver.saveTo(path);
    LoadHandler loader;
    auto loaded = loader.loadDocument(path);
    ASSERT_TRUE(loaded);
    std::set<ShapeId> ids;
    for (const Element* e: loaded->getPage(0)->getSelectedLayer()->getElementsView()) {
        ASSERT_EQ(e->getType(), ELEMENT_SHAPE);
        ids.insert(static_cast<const Shape*>(e)->getId());
    }
    EXPECT_EQ(ids.size(), 3U);
}

TEST_F(ShapeEditing, AssignFreshIdsOnlyTouchesShapes) {
    auto a = makeRect();
    auto b = makeRect();
    auto stroke = makeStroke();
    const ShapeId idA = a->getId();
    const ShapeId idB = b->getId();
    std::vector<Element*> all{a.get(), stroke.get(), b.get()};
    xoj::shape::remapIds(all);
    EXPECT_NE(a->getId(), idA);
    EXPECT_NE(b->getId(), idB);
    EXPECT_NE(a->getId(), b->getId());
}

TEST_F(ShapeEditing, EraserDeletesWholeShape) {
    auto shape = makeRect();
    Shape* sh = shape.get();
    const ShapeId id = sh->getId();
    layer->addElement(xoj::test::writeTo(*layer), std::move(shape));
    Document* doc = control->getDocument();
    StubToolListener listener;
    Settings settings{fs::path{}};
    ToolHandler toolHandler(&listener, &settings);
    ToolHandler* tools = &toolHandler;
    tools->selectTool(TOOL_ERASER);

    for (EraserType type: {ERASER_TYPE_DELETE_STROKE, ERASER_TYPE_DEFAULT}) {
        tools->setEraserType(type);
        UndoRedoHandler undo(*control->getDocument(), control.get());
        NullRedrawable view;
        {
            EraseHandler eraser(&undo, doc, page, tools, &view);
            eraser.erase(60.0, 100.0);  // on the left edge of the rectangle
        }
        EXPECT_EQ(layer->getElements().size(), 0U) << "eraser type " << type;
        ASSERT_TRUE(undo.canUndo());
        undo.undo();
        ASSERT_EQ(layer->getElements().size(), 1U);
        ASSERT_EQ(layer->getElements()[0]->getType(), ELEMENT_SHAPE);
        EXPECT_EQ(static_cast<Shape*>(layer->getElements()[0].get())->getId(), id);
        EXPECT_EQ(layer->getElements()[0].get(), sh);
    }
}

TEST_F(ShapeEditing, EraserMissesFarShape) {
    layer->addElement(xoj::test::writeTo(*layer), makeRect());
    StubToolListener listener;
    Settings settings{fs::path{}};
    ToolHandler toolHandler(&listener, &settings);
    ToolHandler* tools = &toolHandler;
    tools->selectTool(TOOL_ERASER);
    tools->setEraserType(ERASER_TYPE_DELETE_STROKE);
    UndoRedoHandler undo(*control->getDocument(), control.get());
    NullRedrawable view;
    {
        EraseHandler eraser(&undo, control->getDocument(), page, tools, &view);
        eraser.erase(400.0, 400.0);
    }
    EXPECT_EQ(layer->getElements().size(), 1U);
    EXPECT_FALSE(undo.canUndo());
}

namespace {
auto orderOf(Layer* layer) -> std::vector<const Element*> {
    std::vector<const Element*> order;
    for (const auto& e: layer->getElements()) {
        order.push_back(e.get());
    }
    return order;
}
}  // namespace

/// One default-eraser gesture that deletes a shape and cuts a stroke: undo and redo restore the exact z-order
TEST_F(ShapeEditing, MixedEraserGestureKeepsZOrder) {
    for (bool shapeBelow: {true, false}) {
        for (bool shapeFirst: {true, false}) {
            SCOPED_TRACE(testing::Message() << "shapeBelow=" << shapeBelow << " shapeFirst=" << shapeFirst);
            layer->clearNoFree(xoj::test::writeTo(*layer));
            auto shape = makeRect();  // left edge at x = 60
            auto stroke = std::make_unique<Stroke>();
            stroke->setToolType(StrokeTool::PEN);
            stroke->setWidth(1.41);
            stroke->setColor(Color(0x000000U));
            for (int x = 200; x <= 400; x += 10) {
                stroke->addPoint(Point(x, 300));
            }
            const Element* shapePtr = shape.get();
            const Element* strokePtr = stroke.get();
            if (shapeBelow) {
                layer->addElement(xoj::test::writeTo(*layer), std::move(shape));
                layer->addElement(xoj::test::writeTo(*layer), std::move(stroke));
            } else {
                layer->addElement(xoj::test::writeTo(*layer), std::move(stroke));
                layer->addElement(xoj::test::writeTo(*layer), std::move(shape));
            }
            const auto before = orderOf(layer);
            ASSERT_EQ(before.size(), 2U);

            StubToolListener listener;
            Settings settings{fs::path{}};
            ToolHandler tools(&listener, &settings);
            tools.selectTool(TOOL_ERASER);
            tools.setEraserType(ERASER_TYPE_DEFAULT);
            UndoRedoHandler undo(*control->getDocument(), control.get());
            NullRedrawable view;
            {
                EraseHandler eraser(&undo, control->getDocument(), page, &tools, &view);
                if (shapeFirst) {
                    eraser.erase(60.0, 100.0);
                    eraser.erase(300.0, 300.0);
                } else {
                    eraser.erase(300.0, 300.0);
                    eraser.erase(60.0, 100.0);
                }
            }
            const auto after = orderOf(layer);
            // the shape is gone, the stroke is cut in (at least) two pieces, none of them the original
            ASSERT_GE(after.size(), 2U);
            for (const Element* e: after) {
                EXPECT_NE(e, shapePtr);
                EXPECT_NE(e, strokePtr);
            }

            ASSERT_TRUE(undo.canUndo());
            undo.undo();
            EXPECT_EQ(orderOf(layer), before);
            undo.redo();
            EXPECT_EQ(orderOf(layer), after);
            undo.undo();
            EXPECT_EQ(orderOf(layer), before);
        }
    }
}
