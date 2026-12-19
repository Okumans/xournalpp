#include <cstddef>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <zlib.h>

#include "control/xojfile/LegacyXoppExportHandler.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/Document.h"
#include "model/Element.h"
#include "model/Layer.h"
#include "model/LineStyle.h"
#include "model/Shape.h"
#include "model/ShapeFlatten.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/Color.h"
#include "util/PathUtil.h"

#include "filesystem.h"

namespace {
using P = xoj::util::Point<double>;

fs::path tmpFile(const char* name) { return Util::getTmpDirSubfolder() / name; }

std::unique_ptr<Shape> rectangle(std::optional<Color> fill) {
    ShapeStyle st;
    st.fill = fill;
    st.width = 2.0;
    return Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0xff0000U), st);
}

std::unique_ptr<Shape> arrow() {
    ShapeStyle st;
    st.endHead = ArrowHead::Arrow;
    return Shape::makeLinear(ShapeKind::Arrow, {{10, 10}, {110, 60}}, Color(0x00ff00U), st);
}

std::unique_ptr<Shape> line() {
    return Shape::makeLinear(ShapeKind::Line, {{10, 10}, {110, 60}}, Color(0x0000ffU), ShapeStyle{});
}

std::unique_ptr<Document> makeDoc(std::vector<std::unique_ptr<Shape>> shapes) {
    auto doc = std::make_unique<Document>(nullptr);
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    auto* layer = page->getSelectedLayer();
    for (auto& s: shapes) {
        layer->addElement(std::move(s));
    }
    doc->addPage(page);
    return doc;
}

std::string readGz(const fs::path& path) {
    std::string xml;
    gzFile f = gzopen(path.string().c_str(), "rb");
    if (!f) {
        return xml;
    }
    char buf[4096];
    int n;
    while ((n = gzread(f, buf, sizeof(buf))) > 0) {
        xml.append(buf, static_cast<size_t>(n));
    }
    gzclose(f);
    return xml;
}

size_t count(const std::string& hay, const std::string& needle) {
    size_t n = 0;
    for (size_t pos = hay.find(needle); pos != std::string::npos; pos = hay.find(needle, pos + 1)) {
        ++n;
    }
    return n;
}

const Stroke* asStroke(const ElementPtr& e) { return dynamic_cast<const Stroke*>(e.get()); }
}  // namespace

TEST(LegacyExport, FlattenUnfilledRectangleIsOneClosedStroke) {
    auto els = xoj::shape::flattenToElements(*rectangle(std::nullopt));
    ASSERT_EQ(els.size(), 1U);
    ASSERT_EQ(els[0]->getType(), ELEMENT_STROKE);
    const auto& pts = asStroke(els[0])->getPointVector();
    ASSERT_GE(pts.size(), 2U);
    EXPECT_EQ(pts.front().x, pts.back().x);
    EXPECT_EQ(pts.front().y, pts.back().y);
    EXPECT_EQ(asStroke(els[0])->getFill(), -1);
}

TEST(LegacyExport, FlattenFilledShapeIsFillThenOutline) {
    auto els = xoj::shape::flattenToElements(*rectangle(Color(0x80, 0xff, 0x00, 0x40)));
    ASSERT_EQ(els.size(), 2U);
    ASSERT_EQ(els[0]->getType(), ELEMENT_STROKE);
    ASSERT_EQ(els[1]->getType(), ELEMENT_STROKE);
    const Stroke* fill = asStroke(els[0]);
    EXPECT_EQ(fill->getFill(), 0x40);
    EXPECT_EQ(fill->getColor().red, 0x80);
    EXPECT_EQ(fill->getColor().green, 0xff);
    EXPECT_EQ(fill->getColor().blue, 0x00);
    EXPECT_EQ(fill->getColor().alpha, 0xff);
    EXPECT_EQ(fill->getToolType(), StrokeTool::PEN);
    EXPECT_DOUBLE_EQ(fill->getWidth(), 0.5);
    const Stroke* outline = asStroke(els[1]);
    EXPECT_EQ(outline->getFill(), -1);
    EXPECT_EQ(outline->getColor().red, 0xff);
    EXPECT_DOUBLE_EQ(outline->getWidth(), 2.0);
}

TEST(LegacyExport, OpacityScalesFillAlpha) {
    ShapeStyle st;
    st.fill = Color(0x80, 0xff, 0x00, 200);
    st.opacity = 0.5;
    st.width = 2.0;
    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0xff0000U), st);
    auto els = xoj::shape::flattenToElements(*shape);
    ASSERT_EQ(els.size(), 2U);
    EXPECT_NEAR(asStroke(els[0])->getFill(), 100, 1);
    // Strokes have no opacity: the outline keeps its colour
    EXPECT_EQ(asStroke(els[1])->getColor(), Color(0xff0000U));
    EXPECT_EQ(asStroke(els[1])->getFill(), -1);
}

TEST(LegacyExport, FlattenArrowIsBodyPlusHead) {
    auto els = xoj::shape::flattenToElements(*arrow());
    EXPECT_EQ(els.size(), 2U);
    for (auto& e: els) {
        EXPECT_EQ(e->getType(), ELEMENT_STROKE);
    }
}

TEST(LegacyExport, DashedArrowHasDashedBodyAndSolidHead) {
    ShapeStyle st;
    st.endHead = ArrowHead::Arrow;
    LineStyle dashed;
    dashed.setDashes({6.0, 3.0});
    st.lineStyle = dashed;
    auto shape = Shape::makeLinear(ShapeKind::Arrow, {{10, 10}, {110, 60}}, Color(0x00ff00U), st);
    auto els = xoj::shape::flattenToElements(*shape);
    ASSERT_EQ(els.size(), 2U);
    EXPECT_TRUE(static_cast<const Stroke*>(els[0].get())->getLineStyle().hasDashes());
    EXPECT_FALSE(static_cast<const Stroke*>(els[1].get())->getLineStyle().hasDashes());
}

TEST(LegacyExport, DashedRectangleIsDashedEverywhere) {
    ShapeStyle st;
    LineStyle dashed;
    dashed.setDashes({6.0, 3.0});
    st.lineStyle = dashed;
    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{50, 50}, 40, 20, 0}, Color(0x00ff00U), st);
    auto els = xoj::shape::flattenToElements(*shape);
    ASSERT_EQ(els.size(), 1U);
    EXPECT_TRUE(static_cast<const Stroke*>(els[0].get())->getLineStyle().hasDashes());
}

TEST(LegacyExport, WritesVersion6WithoutShapeTags) {
    std::vector<std::unique_ptr<Shape>> shapes;
    shapes.push_back(rectangle(std::nullopt));
    shapes.push_back(rectangle(Color(0x80, 0xff, 0x00, 0x40)));
    shapes.push_back(arrow());
    shapes.push_back(line());
    size_t expected = 0;
    for (auto& s: shapes) {
        expected += xoj::shape::flattenToElements(*s).size();
    }
    auto doc = makeDoc(std::move(shapes));

    LegacyXoppExportHandler h;
    auto path = tmpFile("legacy-export.xopp");
    h.prepareSave(doc.get(), path);
    h.saveTo(path);

    std::string xml = readGz(path);
    ASSERT_FALSE(xml.empty());
    EXPECT_NE(xml.find("fileversion=\"6\""), std::string::npos);
    EXPECT_EQ(xml.find("<shape"), std::string::npos);
    EXPECT_EQ(count(xml, "<stroke "), expected);

    LoadHandler loader;
    auto loaded = loader.loadDocument(path);
    ASSERT_TRUE(loaded);
    size_t strokes = 0;
    for (const Layer* l: loaded->getPage(0)->getLayersView()) {
        for (const Element* e: l->getElementsView()) {
            EXPECT_EQ(e->getType(), ELEMENT_STROKE);
            ++strokes;
        }
    }
    EXPECT_EQ(strokes, expected);
}

TEST(LegacyExport, XojExportFlattensShapes) {
    std::vector<std::unique_ptr<Shape>> shapes;
    shapes.push_back(rectangle(Color(0x80, 0xff, 0x00, 0x40)));
    shapes.push_back(arrow());
    size_t expected = 0;
    for (auto& s: shapes) {
        expected += xoj::shape::flattenToElements(*s).size();
    }
    auto doc = makeDoc(std::move(shapes));

    XojExportHandler h;
    auto path = tmpFile("legacy-export.xoj");
    h.prepareSave(doc.get(), path);
    h.saveTo(path);

    std::string xml = readGz(path);
    ASSERT_FALSE(xml.empty());
    EXPECT_EQ(xml.find("<shape"), std::string::npos);
    EXPECT_EQ(count(xml, "<stroke "), expected);
    // .xoj never has fill
    EXPECT_EQ(xml.find("fill="), std::string::npos);
}
