#include <algorithm>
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
#include "model/Font.h"
#include "model/Layer.h"
#include "model/LineStyle.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/ShapeFlatten.h"
#include "model/ShapeLabelLayout.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "model/XojPage.h"
#include "util/Color.h"
#include "util/PathUtil.h"
#include "util/Rectangle.h"

#include "DocumentEdit.h"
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
        layer->addElement(xoj::test::writeTo(*layer), std::move(s));
    }
    doc->addPage(xoj::test::writeTo(*doc), page);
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

TEST(LegacyExport, BoundArrowFlattensAtStoredPoints) {
    auto target = rectangle(std::nullopt);
    auto bound = arrow();
    bound->setBinding(ShapeEnd::Start, {target->getId()});
    const auto reference = arrow();  // the same arrow, never bound
    // The stored points are the last derived values, and they are what is flattened
    std::vector<std::unique_ptr<Shape>> shapes;
    shapes.push_back(std::move(target));
    shapes.push_back(std::move(bound));
    auto doc = makeDoc(std::move(shapes));
    Layer* layer = doc->getPage(0)->getSelectedLayer();
    xoj::shape::rerouteBindings(*layer, xoj::shape::LayerBindingTargets(*layer));
    const auto* stored = static_cast<const Shape*>(layer->getElementsView()[1]);
    ASSERT_NE(stored->getPoints()[0], reference->getPoints()[0]);
    const auto flat = xoj::shape::flattenToElements(*stored);
    ASSERT_FALSE(flat.empty());
    const auto* body = static_cast<const Stroke*>(flat[0].get());
    EXPECT_EQ(body->getPoint(0).x, stored->getPoints()[0].x);
    EXPECT_EQ(body->getPoint(0).y, stored->getPoints()[0].y);

    for (const bool xoj: {false, true}) {
        auto path = tmpFile(xoj ? "legacy-bound.xoj" : "legacy-bound.xopp");
        if (xoj) {
            XojExportHandler h;
            h.prepareSave(doc.get(), path);
            h.saveTo(path);
        } else {
            LegacyXoppExportHandler h;
            h.prepareSave(doc.get(), path);
            h.saveTo(path);
        }
        const std::string xml = readGz(path);
        ASSERT_FALSE(xml.empty());
        EXPECT_EQ(xml.find("<shape"), std::string::npos);
        EXPECT_EQ(xml.find("start="), std::string::npos);
        EXPECT_EQ(xml.find(" end="), std::string::npos);

        LoadHandler loader;
        auto loaded = loader.loadDocument(path);
        ASSERT_TRUE(loaded);
        for (const Layer* l: loaded->getPage(0)->getLayersView()) {
            for (const Element* e: l->getElementsView()) {
                EXPECT_EQ(e->getType(), ELEMENT_STROKE);
            }
        }
    }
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

namespace {
std::unique_ptr<Text> makeLabel(const std::string& text) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Serif", 14));
    t->setAlignment(TextAlignment::CENTER);
    t->setColor(Color(0xff336699U));
    t->setText(text);
    t->setBold(0, 5, true);
    return t;
}
}  // namespace

TEST(LegacyExport, LabelBecomesTextBox) {
    auto shape = rectangle(std::nullopt);
    shape->setLabel(makeLabel("alpha beta"));
    const auto* label = shape->getLabel();
    ASSERT_NE(label, nullptr);

    auto els = xoj::shape::flattenToElements(*shape);
    ASSERT_EQ(els.size(), 2U);
    ASSERT_EQ(els[0]->getType(), ELEMENT_STROKE);
    ASSERT_EQ(els[1]->getType(), ELEMENT_TEXT);
    const auto* text = static_cast<const Text*>(els[1].get());
    EXPECT_EQ(text->getText(), "alpha beta");
    EXPECT_EQ(text->getFontName(), "Serif");
    EXPECT_DOUBLE_EQ(text->getFontSize(), 14);
    EXPECT_EQ(text->getColor(), Color(0xff336699U));
    EXPECT_EQ(text->getAlign(), TextAlignment::CENTER);
    EXPECT_EQ(text->serializeStyleRuns(), label->serializeStyleRuns());
    EXPECT_FALSE(text->serializeStyleRuns().empty());
    // The label is still the shape's own
    EXPECT_NE(text, label);
    EXPECT_EQ(shape->getLabel(), label);

    // Placed at the label box: the text block is centred on it
    const auto box = shape->getLabelBox();
    const auto& m = text->getTransformation();
    EXPECT_DOUBLE_EQ(m.xx, 1.0);
    EXPECT_DOUBLE_EQ(m.yy, 1.0);
    EXPECT_DOUBLE_EQ(m.xy, 0.0);
    EXPECT_DOUBLE_EQ(m.yx, 0.0);
    EXPECT_NEAR(m.shift.x + text->getWrap() / 2.0, box.centre.x, 1e-9);
    EXPECT_NEAR(m.shift.y + text->getNaturalSize().height / 2.0, box.centre.y, 1e-9);
}

TEST(LegacyExport, RotatedLabelIsUnrotated) {
    ShapeStyle st;
    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 100, 60, 0.9}, Color(0xff0000U), st);
    shape->setLabel(makeLabel("alpha beta"));
    EXPECT_NEAR(shape->getLabelBox().angle, 0.9, 1e-12);
    auto els = xoj::shape::flattenToElements(*shape);
    ASSERT_EQ(els.size(), 2U);
    ASSERT_EQ(els[1]->getType(), ELEMENT_TEXT);
    const auto* text = static_cast<const Text*>(els[1].get());
    const auto& m = text->getTransformation();
    EXPECT_DOUBLE_EQ(m.xx, 1.0);
    EXPECT_DOUBLE_EQ(m.yy, 1.0);
    EXPECT_DOUBLE_EQ(m.yx, 0.0);
    EXPECT_DOUBLE_EQ(m.xy, 0.0);
    // Still centred on the label's centre
    const auto box = shape->getLabelBox();
    EXPECT_NEAR(m.shift.x + text->getWrap() / 2.0, box.centre.x, 1e-9);
    EXPECT_NEAR(m.shift.y + text->getNaturalSize().height / 2.0, box.centre.y, 1e-9);
}

TEST(LegacyExport, LabelsAreWrittenAsTextByBothLegacyFormats) {
    auto labelled = [] {
        std::vector<std::unique_ptr<Shape>> shapes;
        auto r = rectangle(std::nullopt);
        r->setLabel(makeLabel("alpha beta"));
        shapes.push_back(std::move(r));
        auto a = arrow();
        a->setLabel(makeLabel("gamma delta"));
        shapes.push_back(std::move(a));
        return shapes;
    };

    {
        auto doc = makeDoc(labelled());
        LegacyXoppExportHandler h;
        auto path = tmpFile("legacy-label.xopp");
        h.prepareSave(doc.get(), path);
        h.saveTo(path);
        const std::string xml = readGz(path);
        EXPECT_EQ(xml.find("<shape"), std::string::npos);
        EXPECT_EQ(xml.find("<label"), std::string::npos);
        EXPECT_EQ(count(xml, "<text "), 2U);

        LoadHandler loader;
        auto loaded = loader.loadDocument(path);
        ASSERT_TRUE(loaded);
        std::vector<const Text*> texts;
        for (const Layer* l: loaded->getPage(0)->getLayersView()) {
            for (const Element* e: l->getElementsView()) {
                if (e->getType() == ELEMENT_TEXT) {
                    texts.push_back(static_cast<const Text*>(e));
                }
            }
        }
        ASSERT_EQ(texts.size(), 2U);
        EXPECT_EQ(texts[0]->getText(), "alpha beta");
        EXPECT_EQ(texts[0]->getFontName(), "Serif");
        EXPECT_EQ(texts[0]->getAlign(), TextAlignment::CENTER);
        EXPECT_EQ(texts[1]->getText(), "gamma delta");
        EXPECT_FALSE(texts[0]->serializeStyleRuns().empty());
    }
    {
        auto doc = makeDoc(labelled());
        XojExportHandler h;
        auto path = tmpFile("legacy-label.xoj");
        h.prepareSave(doc.get(), path);
        h.saveTo(path);
        const std::string xml = readGz(path);
        EXPECT_EQ(xml.find("<shape"), std::string::npos);
        EXPECT_EQ(xml.find("<label"), std::string::npos);
        EXPECT_EQ(count(xml, "<text "), 2U);
        EXPECT_NE(xml.find(">alpha beta</text>"), std::string::npos) << xml;
    }
}

namespace {
xoj::util::Rectangle<double> labelHoleOf(const Shape& shape) {
    const auto& box = shape.getLabel()->getBoundingBox();
    return {box.x - xoj::shape::LINEAR_LABEL_GAP, box.y - xoj::shape::LINEAR_LABEL_GAP,
            box.width + 2 * xoj::shape::LINEAR_LABEL_GAP, box.height + 2 * xoj::shape::LINEAR_LABEL_GAP};
}

/// Returns true if the open segment (a, b) intersects the strict interior of `hole`
bool segmentCrossesStrictInterior(P a, P b, const xoj::util::Rectangle<double>& hole) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {a.x - hole.x, hole.x + hole.width - a.x, a.y - hole.y, hole.y + hole.height - a.y};
    double tEnter = 0.0;
    double tExit = 1.0;
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0.0) {
            if (q[i] <= 0.0) {
                return false;
            }
        } else {
            const double t = q[i] / p[i];
            if (p[i] < 0.0) {
                tEnter = std::max(tEnter, t);
            } else {
                tExit = std::min(tExit, t);
            }
        }
    }
    return tExit - tEnter > 1e-6;
}
}  // namespace

TEST(LegacyExport, StraightLabelledArrowClipsBodyAroundLabelHole) {
    ShapeStyle st;
    st.startHead = ArrowHead::Arrow;
    st.endHead = ArrowHead::Arrow;
    st.width = 2.0;
    LineStyle dashed;
    dashed.setDashes({6.0, 3.0});
    st.lineStyle = dashed;
    auto shape = Shape::makeLinear(ShapeKind::Arrow, {{0, 100}, {300, 100}}, Color(0x00ff00U), st);
    shape->setTimestamp(4242);
    shape->setAudioFilename("note.m4a");
    shape->setLabel(makeLabel("mid"));

    const auto hole = labelHoleOf(*shape);
    const auto els = xoj::shape::flattenToElements(*shape);
    // 2 clipped body strokes + 2 unclipped arrow heads + 1 label text
    ASSERT_EQ(els.size(), 5U);
    ASSERT_EQ(els[4]->getType(), ELEMENT_TEXT);

    const Stroke* leftBody = asStroke(els[0]);
    const Stroke* rightBody = asStroke(els[1]);
    ASSERT_NE(leftBody, nullptr);
    ASSERT_NE(rightBody, nullptr);
    EXPECT_TRUE(leftBody->getLineStyle().hasDashes());
    EXPECT_TRUE(rightBody->getLineStyle().hasDashes());
    EXPECT_DOUBLE_EQ(leftBody->getWidth(), 2.0);
    EXPECT_DOUBLE_EQ(rightBody->getWidth(), 2.0);
    EXPECT_EQ(leftBody->getColor(), Color(0x00ff00U));
    EXPECT_EQ(rightBody->getColor(), Color(0x00ff00U));

    EXPECT_NEAR(leftBody->getPoint(0).x, 0.0, 0.01);
    EXPECT_NEAR(leftBody->getPointVector().back().x, hole.x, 0.01);
    EXPECT_NEAR(rightBody->getPoint(0).x, hole.x + hole.width, 0.01);
    EXPECT_NEAR(rightBody->getPointVector().back().x, 300.0, 0.01);

    for (const Stroke* body: {leftBody, rightBody}) {
        const auto& pts = body->getPointVector();
        for (size_t i = 1; i < pts.size(); ++i) {
            EXPECT_FALSE(segmentCrossesStrictInterior({pts[i - 1].x, pts[i - 1].y}, {pts[i].x, pts[i].y}, hole));
        }
    }

    // Heads remain solid and intact
    const Stroke* startHead = asStroke(els[2]);
    const Stroke* endHead = asStroke(els[3]);
    ASSERT_NE(startHead, nullptr);
    ASSERT_NE(endHead, nullptr);
    EXPECT_FALSE(startHead->getLineStyle().hasDashes());
    EXPECT_FALSE(endHead->getLineStyle().hasDashes());
    EXPECT_EQ(startHead->getPointVector().size(), 3U);
    EXPECT_EQ(endHead->getPointVector().size(), 3U);

    // Audio metadata preserved on first emitted stroke
    EXPECT_EQ(leftBody->getTimestamp(), 4242U);
    EXPECT_EQ(leftBody->getAudioFilename(), "note.m4a");
    EXPECT_EQ(rightBody->getTimestamp(), 0U);
    EXPECT_TRUE(rightBody->getAudioFilename().empty());
}

TEST(LegacyExport, CurvedLabelledArrowClipsBodyAroundLabelHole) {
    ShapeStyle st;
    st.endHead = ArrowHead::Arrow;
    st.pathMode = PathMode::Curved;
    st.width = 2.0;
    auto shape = Shape::makeLinear(ShapeKind::Arrow, {{0, 120}, {150, 20}, {300, 120}}, Color(0x0000ffU), st);
    shape->setLabel(makeLabel("curve"));

    const auto hole = labelHoleOf(*shape);
    const auto els = xoj::shape::flattenToElements(*shape);
    // 2 multi-point curved body strokes + 1 head + 1 label text
    ASSERT_EQ(els.size(), 4U);
    ASSERT_EQ(els[3]->getType(), ELEMENT_TEXT);

    const Stroke* firstBody = asStroke(els[0]);
    const Stroke* secondBody = asStroke(els[1]);
    ASSERT_NE(firstBody, nullptr);
    ASSERT_NE(secondBody, nullptr);
    EXPECT_GT(firstBody->getPointVector().size(), 2U);
    EXPECT_GT(secondBody->getPointVector().size(), 2U);

    for (const Stroke* body: {firstBody, secondBody}) {
        const auto& pts = body->getPointVector();
        for (size_t i = 1; i < pts.size(); ++i) {
            EXPECT_FALSE(segmentCrossesStrictInterior({pts[i - 1].x, pts[i - 1].y}, {pts[i].x, pts[i].y}, hole));
        }
    }
    EXPECT_EQ(asStroke(els[2])->getPointVector().size(), 3U);
}

TEST(LegacyExport, UnlabelledLinearAndClosedLabelledShapesUnchanged) {
    auto unlabelled = arrow();
    const auto unlabelledEls = xoj::shape::flattenToElements(*unlabelled);
    ASSERT_EQ(unlabelledEls.size(), 2U);
    EXPECT_EQ(unlabelledEls[0]->getType(), ELEMENT_STROKE);
    EXPECT_EQ(unlabelledEls[1]->getType(), ELEMENT_STROKE);

    auto closed = rectangle(Color(0x80, 0xff, 0x00, 0x40));
    closed->setLabel(makeLabel("box"));
    const auto closedEls = xoj::shape::flattenToElements(*closed);
    ASSERT_EQ(closedEls.size(), 3U);
    EXPECT_EQ(closedEls[0]->getType(), ELEMENT_STROKE);
    EXPECT_EQ(closedEls[1]->getType(), ELEMENT_STROKE);
    EXPECT_EQ(closedEls[2]->getType(), ELEMENT_TEXT);
}

TEST(LegacyExport, ArrowCompletelyCoveredByLabelHoleEmitsHeadsAndLabelOnly) {
    ShapeStyle st;
    st.startHead = ArrowHead::Arrow;
    st.endHead = ArrowHead::Arrow;
    auto shape = Shape::makeLinear(ShapeKind::Arrow, {{100, 100}, {108, 100}}, Color(0xff0000U), st);
    shape->setTimestamp(99);
    shape->setAudioFilename("short.m4a");
    shape->setLabel(makeLabel("very wide label covering the arrow"));

    const auto els = xoj::shape::flattenToElements(*shape);
    // 0 body strokes + 2 unclipped heads + 1 label text
    ASSERT_EQ(els.size(), 3U);
    ASSERT_EQ(els[0]->getType(), ELEMENT_STROKE);
    ASSERT_EQ(els[1]->getType(), ELEMENT_STROKE);
    ASSERT_EQ(els[2]->getType(), ELEMENT_TEXT);

    const Stroke* firstHead = asStroke(els[0]);
    EXPECT_FALSE(firstHead->getPointVector().empty());
    EXPECT_EQ(firstHead->getTimestamp(), 99U);
    EXPECT_EQ(firstHead->getAudioFilename(), "short.m4a");
}
