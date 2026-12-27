#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>
#include <zlib.h>

#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/Document.h"
#include "model/Font.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/PageRef.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/StrokeStyle.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "model/XojPage.h"
#include "util/Color.h"
#include "util/PathUtil.h"
#include "util/raii/CairoWrappers.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {
using P = xoj::util::Point<double>;
constexpr double TOL = 1e-6;

std::unique_ptr<Document> load(const fs::path& p) {
    LoadHandler h;
    return h.loadDocument(p);
}

std::vector<const Shape*> shapesOf(const Document& doc) {
    std::vector<const Shape*> out;
    for (const Layer* l: doc.getPage(0)->getLayersView()) {
        for (const Element* e: l->getElementsView()) {
            if (e->getType() == ELEMENT_SHAPE) {
                out.push_back(dynamic_cast<const Shape*>(e));
            }
        }
    }
    return out;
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

std::vector<std::unique_ptr<Shape>> sampleShapes() {
    std::vector<std::unique_ptr<Shape>> v;
    ShapeStyle rs;
    rs.fill = Color(0x80, 0xff, 0x00, 0x40);
    rs.corners = ShapeCorners::Round;
    rs.width = 2.5;
    v.push_back(Shape::makeClosed(ShapeKind::Rectangle, {{100.25, 120.5}, 80, 40, 0.7}, Color(0xff0000U), rs));
    ShapeStyle ds;
    ds.corners = ShapeCorners::Sharp;
    v.push_back(Shape::makeClosed(ShapeKind::Diamond, {{200, 220}, 60, 61, -1.2}, Color(0x0000ffU), ds));
    v.push_back(Shape::makeClosed(ShapeKind::Ellipse, {{300, 320}, 70, 30, 0}, Color(0x123456U), ShapeStyle{}));
    ShapeStyle ls;
    ls.lineStyle = StrokeStyle::parseStyle("dash");
    v.push_back(Shape::makeLinear(ShapeKind::Line, {{10, 10}, {110.5, 60.25}}, Color(0x000000U), ls));
    ShapeStyle as;
    as.endHead = ArrowHead::Arrow;
    v.push_back(Shape::makeLinear(ShapeKind::Arrow, {{10, 10}, {110, 60}, {150, 90}}, Color(0x00ff00U), as));
    ShapeStyle das;
    das.startHead = ArrowHead::Triangle;
    das.endHead = ArrowHead::Dot;
    v.push_back(Shape::makeLinear(ShapeKind::Arrow, {{20, 20}, {120, 70}}, Color(0x00ff00U), das));
    return v;
}

fs::path tmpFile(const char* name) { return Util::getTmpDirSubfolder() / name; }

}  // namespace

TEST(ShapeFileFormat, SaveLoadRoundTrip) {
    auto doc = makeDoc(sampleShapes());
    auto orig = shapesOf(*doc);
    ASSERT_EQ(orig.size(), 6U);

    SaveHandler saver;
    auto path = tmpFile("shapes-roundtrip.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);

    auto loaded = load(path);
    ASSERT_TRUE(loaded);
    auto got = shapesOf(*loaded);
    ASSERT_EQ(got.size(), orig.size());
    for (size_t i = 0; i < orig.size(); ++i) {
        const Shape *a = orig[i], *b = got[i];
        EXPECT_EQ(a->getKind(), b->getKind());
        EXPECT_EQ(a->getId(), b->getId());
        EXPECT_EQ(a->getColor(), b->getColor());
        EXPECT_EQ(a->getStyle(), b->getStyle());
        if (a->isClosed()) {
            const auto &fa = a->getFrame(), &fb = b->getFrame();
            EXPECT_NEAR(fa.centre.x, fb.centre.x, TOL);
            EXPECT_NEAR(fa.centre.y, fb.centre.y, TOL);
            EXPECT_NEAR(fa.width, fb.width, TOL);
            EXPECT_NEAR(fa.height, fb.height, TOL);
            EXPECT_NEAR(fa.angle, fb.angle, TOL);
        } else {
            ASSERT_EQ(a->getPoints().size(), b->getPoints().size());
            for (size_t k = 0; k < a->getPoints().size(); ++k) {
                EXPECT_NEAR(a->getPoints()[k].x, b->getPoints()[k].x, TOL);
                EXPECT_NEAR(a->getPoints()[k].y, b->getPoints()[k].y, TOL);
            }
        }
    }
}

TEST(ShapeFileFormat, WritesVersion7) {
    auto doc = makeDoc(sampleShapes());
    SaveHandler saver;
    auto path = tmpFile("shapes-version.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);

    // .xopp is gzipped
    std::string xml;
    {
        gzFile f = gzopen(path.string().c_str(), "rb");
        ASSERT_TRUE(f);
        char buf[4096];
        int n;
        while ((n = gzread(f, buf, sizeof(buf))) > 0) {
            xml.append(buf, static_cast<size_t>(n));
        }
        gzclose(f);
    }
    EXPECT_NE(xml.find("fileversion=\"7\""), std::string::npos) << xml.substr(0, 200);
    EXPECT_NE(xml.find("<shape "), std::string::npos);
}

TEST(ShapeFileFormat, LoadsFixture) {
    auto doc = load(GET_TESTFILE(u8"shapes-v7.xopp"));
    ASSERT_TRUE(doc);
    auto shapes = shapesOf(*doc);
    ASSERT_EQ(shapes.size(), 10U);
    EXPECT_EQ(shapes[0]->getKind(), ShapeKind::Rectangle);
    EXPECT_EQ(shapes[0]->getId(), 0xa1U);
    ASSERT_TRUE(shapes[0]->getStyle().fill.has_value());
    EXPECT_EQ(shapes[0]->getStyle().fill->alpha, 0x80);
    EXPECT_EQ(shapes[1]->getStyle().corners, ShapeCorners::Sharp);
    EXPECT_EQ(shapes[3]->getKind(), ShapeKind::Line);
    EXPECT_TRUE(shapes[3]->getStyle().lineStyle.hasDashes());
    EXPECT_EQ(shapes[4]->getPoints().size(), 3U);
    EXPECT_EQ(shapes[4]->getStyle().endHead, ArrowHead::Arrow);
    EXPECT_EQ(shapes[5]->getStyle().startHead, ArrowHead::Arrow);
    for (size_t i = 0; i < 6; ++i) {
        EXPECT_EQ(shapes[i]->getLabel(), nullptr);
    }

    // A label with a style run, then a label written before the points
    const Text* l6 = shapes[6]->getLabel();
    ASSERT_NE(l6, nullptr);
    EXPECT_EQ(l6->getText(), "alpha beta");
    EXPECT_EQ(l6->getFontSize(), 14);
    EXPECT_EQ(l6->getColor(), Color(0xff0000ffU));
    EXPECT_EQ(l6->getAlign(), TextAlignment::CENTER);
    EXPECT_EQ(l6->getStyleRuns().size(), 1U);
    const Text* l7 = shapes[7]->getLabel();
    ASSERT_NE(l7, nullptr);
    EXPECT_EQ(l7->getText(), "to the right");
    EXPECT_EQ(l7->getAlign(), TextAlignment::LEFT);
    EXPECT_EQ(shapes[7]->getPoints().size(), 2U);
}

TEST(ShapeFileFormat, Version6FileUnchanged) {
    for (auto name: {u8"test1.xoj", u8"test1.unzipped.xoj", u8"packaged_xopp/test.xopp"}) {
        auto doc = load(GET_TESTFILE(name));
        ASSERT_TRUE(doc);
        EXPECT_TRUE(shapesOf(*doc).empty());
        size_t n = 0;
        for (const Layer* l: doc->getPage(0)->getLayersView()) {
            n += l->getElementsView().size();
        }
        EXPECT_EQ(n, 1U);  // a single text element
    }
}

namespace {
fs::path writeXml(const char* name, const std::string& layerContent) {
    auto path = tmpFile(name);
    std::ofstream out(path);
    out << "<?xml version=\"1.0\" standalone=\"no\"?>\n<xournal creator=\"t\" fileversion=\"7\">\n"
           "<page width=\"100\" height=\"100\"><background type=\"solid\" color=\"#ffffffff\" style=\"plain\"/>"
           "<layer>"
        << layerContent << "</layer></page></xournal>\n";
    return path;
}
}  // namespace

TEST(ShapeFileFormat, UnknownKindSkipped) {
    auto doc = load(writeXml(
            "shapes-unknown.xopp",
            R"(<shape id="1" kind="hexagon" color="#000000ff" width="1" x="1" y="1" w="1" h="1" angle="0"/>)"));
    ASSERT_TRUE(doc);
    EXPECT_EQ(doc->getPage(0)->getLayersView()[0]->getElementsView().size(), 0U);
}

TEST(ShapeFileFormat, MissingIdGetsFreshId) {
    auto doc =
            load(writeXml("shapes-noid.xopp",
                          R"(<shape kind="ellipse" color="#000000ff" width="1" x="1" y="1" w="4" h="4" angle="0"/>)"));
    ASSERT_TRUE(doc);
    auto shapes = shapesOf(*doc);
    ASSERT_EQ(shapes.size(), 1U);
    EXPECT_NE(shapes[0]->getId(), 0U);
}

TEST(ShapeFileFormat, LinearWithTooFewPointsSkipped) {
    auto doc = load(
            writeXml("shapes-short.xopp",
                     R"(<shape kind="line" color="#000000ff" width="1" heads="none none"><points>5 5</points></shape>)"
                     R"(<shape kind="line" color="#000000ff" width="1" heads="none none"></shape>)"
                     R"(<shape kind="line" color="#000000ff" width="1" heads="none none">5 5 20 20</shape>)"));
    ASSERT_TRUE(doc);
    EXPECT_EQ(doc->getPage(0)->getLayersView()[0]->getElementsView().size(), 0U);
}

TEST(ShapeFileFormat, PointsAreAChildElementOfLinearShapes) {
    std::vector<std::unique_ptr<Shape>> shapes;
    shapes.push_back(Shape::makeLinear(ShapeKind::Line, {{10, 10}, {110, 60}}, Color(0x000000U), ShapeStyle{}));
    shapes.push_back(Shape::makeClosed(ShapeKind::Rectangle, {{100, 120}, 80, 40, 0}, Color(0xff0000U), ShapeStyle{}));
    auto doc = makeDoc(std::move(shapes));
    SaveHandler saver;
    auto path = tmpFile("shapes-points-child.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);
    std::string xml;
    {
        gzFile f = gzopen(path.string().c_str(), "rb");
        ASSERT_TRUE(f);
        char buf[4096];
        int n;
        while ((n = gzread(f, buf, sizeof(buf))) > 0) {
            xml.append(buf, static_cast<size_t>(n));
        }
        gzclose(f);
    }
    EXPECT_NE(xml.find("<points>10 10 110 60</points>\n</shape>"), std::string::npos) << xml;
    // Closed shapes have no children
    EXPECT_NE(xml.find("kind=\"rectangle\""), std::string::npos);
    EXPECT_EQ(xml.find("<points>", xml.find("<points>") + 1), std::string::npos);
}

TEST(ShapeFileFormat, UnknownChildOfShapeIsIgnored) {
    std::vector<std::string> errors;
    LoadHandler handler(&errors);
    auto doc = handler.loadDocument(
            writeXml("shapes-extra-child.xopp",
                     R"(<shape kind="arrow" color="#000000ff" width="1" heads="none arrow">)"
                     R"(<annotation font="Sans" size="12">hello <b>there</b></annotation>)"
                     R"(<points>10 10 110 60</points>)"
                     R"(</shape>)"
                     R"(<shape kind="rectangle" color="#000000ff" width="1" x="50" y="50" w="20" h="10" angle="0">)"
                     R"(<future a="1"/></shape>)"));
    ASSERT_TRUE(doc);
    auto shapes = shapesOf(*doc);
    ASSERT_EQ(shapes.size(), 2U);
    ASSERT_EQ(shapes[0]->getPoints().size(), 2U);
    EXPECT_EQ(shapes[0]->getPoints()[1].x, 110);
    EXPECT_EQ(shapes[0]->getStyle().endHead, ArrowHead::Arrow);
    EXPECT_EQ(shapes[1]->getKind(), ShapeKind::Rectangle);
    EXPECT_TRUE(errors.empty()) << errors.front();
}

TEST(ShapeFileFormat, XojExportDoesNotCrashOnShapes) {
    auto doc = makeDoc(sampleShapes());
    XojExportHandler exporter;
    auto path = tmpFile("shapes-export.xoj");
    exporter.prepareSave(doc.get(), path);
    exporter.saveTo(path);
    EXPECT_TRUE(fs::exists(path));
}

namespace {
std::string readGzFile(const fs::path& path) {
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

/// Saves a document holding just this shape and returns the XML
std::string saveToXml(std::unique_ptr<Shape> shape, const char* name) {
    std::vector<std::unique_ptr<Shape>> shapes;
    shapes.push_back(std::move(shape));
    auto doc = makeDoc(std::move(shapes));
    SaveHandler saver;
    auto path = tmpFile(name);
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);
    return readGzFile(path);
}

std::unique_ptr<Shape> plainRectangle(double opacity) {
    ShapeStyle st;
    st.opacity = opacity;
    return Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0xff0000U), st);
}

/// Loads the shape of a document written as `xml`, whose <shape> tag has `extraAttr` added
std::unique_ptr<Document> loadWithShapeAttribute(std::string xml, const std::string& extraAttr, const char* name) {
    const size_t pos = xml.find("<shape ");
    EXPECT_NE(pos, std::string::npos);
    xml.insert(pos + std::string("<shape ").size(), extraAttr + " ");
    auto path = tmpFile(name);
    gzFile f = gzopen(path.string().c_str(), "wb");
    EXPECT_TRUE(f);
    gzwrite(f, xml.data(), static_cast<unsigned>(xml.size()));
    gzclose(f);
    return load(path);
}
}  // namespace

TEST(ShapeFileFormat, OpacityRoundTrips) {
    const auto xml = saveToXml(plainRectangle(0.4), "shapes-opacity.xopp");
    EXPECT_NE(xml.find("opacity=\"0.4\""), std::string::npos) << xml;
    auto loaded = loadWithShapeAttribute(xml, "", "shapes-opacity-reload.xopp");
    ASSERT_TRUE(loaded);
    auto got = shapesOf(*loaded);
    ASSERT_EQ(got.size(), 1U);
    EXPECT_NEAR(got[0]->getStyle().opacity, 0.4, 1e-3);

    EXPECT_EQ(saveToXml(plainRectangle(1.0), "shapes-opaque.xopp").find("opacity"), std::string::npos);
}

TEST(ShapeFileFormat, OpacityOutOfRangeIsClamped) {
    const auto xml = saveToXml(plainRectangle(1.0), "shapes-opacity-src.xopp");
    auto high = loadWithShapeAttribute(xml, "opacity=\"7\"", "shapes-opacity-high.xopp");
    ASSERT_TRUE(high);
    ASSERT_EQ(shapesOf(*high).size(), 1U);
    EXPECT_DOUBLE_EQ(shapesOf(*high)[0]->getStyle().opacity, 1.0);

    auto low = loadWithShapeAttribute(xml, "opacity=\"-1\"", "shapes-opacity-low.xopp");
    ASSERT_TRUE(low);
    ASSERT_EQ(shapesOf(*low).size(), 1U);
    EXPECT_DOUBLE_EQ(shapesOf(*low)[0]->getStyle().opacity, 0.0);
}

namespace {
std::unique_ptr<Text> makeLabel(const std::string& text, double size = 12) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", size));
    t->setAlignment(TextAlignment::CENTER);
    t->setColor(Color(0xff336699U));
    t->setText(text);
    return t;
}

void expectSameLabel(const Shape& a, const Shape& b) {
    ASSERT_NE(a.getLabel(), nullptr);
    ASSERT_NE(b.getLabel(), nullptr);
    const Text &la = *a.getLabel(), &lb = *b.getLabel();
    EXPECT_EQ(la.getText(), lb.getText());
    EXPECT_EQ(la.getFontName(), lb.getFontName());
    EXPECT_DOUBLE_EQ(la.getFontSize(), lb.getFontSize());
    EXPECT_EQ(la.getColor(), lb.getColor());
    EXPECT_EQ(la.getAlign(), lb.getAlign());
    EXPECT_EQ(la.serializeStyleRuns(), lb.serializeStyleRuns());
    EXPECT_NEAR(la.getWrap(), lb.getWrap(), TOL);
    // The position is derived, not stored: it must come out the same
    const auto &ma = la.getTransformation(), &mb = lb.getTransformation();
    EXPECT_NEAR(ma.xx, mb.xx, TOL);
    EXPECT_NEAR(ma.yx, mb.yx, TOL);
    EXPECT_NEAR(ma.xy, mb.xy, TOL);
    EXPECT_NEAR(ma.yy, mb.yy, TOL);
    EXPECT_NEAR(ma.shift.x, mb.shift.x, TOL);
    EXPECT_NEAR(ma.shift.y, mb.shift.y, TOL);
}
}  // namespace

TEST(ShapeFileFormat, LabelRoundTrips) {
    std::vector<std::unique_ptr<Shape>> shapes;
    // Plain text
    auto plain = Shape::makeClosed(ShapeKind::Ellipse, {{300, 320}, 160, 100, 0}, Color(0x123456U), ShapeStyle{});
    plain->setLabel(makeLabel("plain text"));
    shapes.push_back(std::move(plain));
    // Bold style run
    auto bold = Shape::makeClosed(ShapeKind::Diamond, {{200, 220}, 200, 120, 0}, Color(0x0000ffU), ShapeStyle{});
    auto boldLabel = makeLabel("alpha beta", 14);
    boldLabel->setBold(0, 5, true);
    ASSERT_FALSE(boldLabel->serializeStyleRuns().empty());
    bold->setLabel(std::move(boldLabel));
    shapes.push_back(std::move(bold));
    // A rotated rectangle whose label forces it to grow
    auto rotated =
            Shape::makeClosed(ShapeKind::Rectangle, {{100.25, 120.5}, 80, 20, 0.7}, Color(0xff0000U), ShapeStyle{});
    auto rotatedLabel = makeLabel("one\ntwo\nthree");
    rotatedLabel->setAlignment(TextAlignment::RIGHT);
    rotated->setLabel(std::move(rotatedLabel));
    ASSERT_GT(rotated->getFrame().height, 20);
    shapes.push_back(std::move(rotated));
    // An arrow
    ShapeStyle as;
    as.endHead = ArrowHead::Arrow;
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{10, 10}, {110, 60}, {150, 90}}, Color(0x00ff00U), as);
    arrow->setLabel(makeLabel("a < b & c"));
    shapes.push_back(std::move(arrow));
    // No label at all
    shapes.push_back(Shape::makeClosed(ShapeKind::Rectangle, {{50, 50}, 40, 20, 0}, Color(0x000000U), ShapeStyle{}));

    auto doc = makeDoc(std::move(shapes));
    auto orig = shapesOf(*doc);
    SaveHandler saver;
    auto path = tmpFile("shapes-label-roundtrip.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);
    auto loaded = load(path);
    ASSERT_TRUE(loaded);
    auto got = shapesOf(*loaded);
    ASSERT_EQ(got.size(), 5U);

    for (size_t i = 0; i < 4; ++i) {
        SCOPED_TRACE(i);
        expectSameLabel(*orig[i], *got[i]);
        if (orig[i]->isClosed()) {
            // The frame, grown or not, is what was saved: loading the label does not move it
            EXPECT_NEAR(orig[i]->getFrame().height, got[i]->getFrame().height, TOL);
            EXPECT_NEAR(orig[i]->getFrame().width, got[i]->getFrame().width, TOL);
        }
    }
    EXPECT_EQ(got[4]->getLabel(), nullptr);
    EXPECT_EQ(got[1]->getLabel()->getStyleRuns().size(), 1U);
    EXPECT_EQ(got[3]->getLabel()->getText(), "a < b & c");
    EXPECT_NEAR(got[0]->getLabelBox().centre.x, 300, TOL);

    // Saving what was loaded gives the same file
    SaveHandler saver2;
    auto path2 = tmpFile("shapes-label-roundtrip2.xopp");
    saver2.prepareSave(loaded.get(), path2);
    saver2.saveTo(path2);
    auto again = load(path2);
    ASSERT_TRUE(again);
    auto got2 = shapesOf(*again);
    ASSERT_EQ(got2.size(), 5U);
    for (size_t i = 0; i < 4; ++i) {
        expectSameLabel(*got[i], *got2[i]);
        if (got[i]->isClosed()) {
            EXPECT_EQ(got[i]->getFrame().height, got2[i]->getFrame().height);
        }
    }
}

TEST(ShapeFileFormat, LabelIsTheLastChildAfterThePoints) {
    std::vector<std::unique_ptr<Shape>> shapes;
    auto line = Shape::makeLinear(ShapeKind::Line, {{10, 10}, {110, 60}}, Color(0x000000U), ShapeStyle{});
    line->setLabel(makeLabel("hello"));
    shapes.push_back(std::move(line));
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{100, 120}, 80, 40, 0}, Color(0xff0000U), ShapeStyle{});
    rect->setLabel(makeLabel("hi"));
    shapes.push_back(std::move(rect));
    auto doc = makeDoc(std::move(shapes));
    SaveHandler saver;
    auto path = tmpFile("shapes-label-order.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);
    const std::string xml = readGzFile(path);
    const auto points = xml.find("<points>");
    const auto label = xml.find("<label ");
    ASSERT_NE(points, std::string::npos);
    ASSERT_NE(label, std::string::npos);
    EXPECT_LT(points, label);
    EXPECT_NE(xml.find(">hello</label>"), std::string::npos) << xml;
    // The default alignment of a label is not written, and neither is a position
    const auto labelTag = xml.substr(label, xml.find('>', label) - label);
    EXPECT_EQ(labelTag.find("align="), std::string::npos) << labelTag;
    EXPECT_EQ(labelTag.find("x="), std::string::npos) << labelTag;
    EXPECT_EQ(labelTag.find("matrix="), std::string::npos) << labelTag;
    EXPECT_NE(labelTag.find("font=\"Sans\""), std::string::npos) << labelTag;
    EXPECT_NE(labelTag.find("color=\"#336699ff\""), std::string::npos) << labelTag;
}

TEST(ShapeFileFormat, LabelOrderAndMissingPoints) {
    std::vector<std::string> errors;
    LoadHandler handler(&errors);
    auto doc = handler.loadDocument(writeXml(
            "shapes-label-order-in.xopp",
            // The label before the points
            R"(<shape kind="arrow" color="#000000ff" width="1" heads="none arrow">)"
            R"(<label font="Sans" size="12" color="#000000ff">before</label><points>10 10 110 60</points></shape>)"
            // The label after the points
            R"(<shape kind="line" color="#000000ff" width="1" heads="none none">)"
            R"(<points>10 10 110 60</points><label font="Sans" size="12" color="#000000ff">after</label></shape>)"
            // A closed shape: there are no points
            R"(<shape kind="ellipse" color="#000000ff" width="1" x="50" y="50" w="200" h="100" angle="0">)"
            R"(<label font="Sans" size="12" color="#000000ff">closed</label></shape>)"
            // An empty label, a label with no text: no label
            R"(<shape kind="rectangle" color="#000000ff" width="1" x="50" y="50" w="20" h="10" angle="0">)"
            R"(<label font="Sans" size="12" color="#000000ff"></label></shape>)"
            R"(<shape kind="rectangle" color="#000000ff" width="1" x="50" y="50" w="20" h="10" angle="0">)"
            R"(<label font="Sans" size="12" color="#000000ff"/></shape>)"
            // A label under a shape that is skipped, then a good shape: the label does not leak into it
            R"(<shape kind="hexagon" color="#000000ff" width="1" x="1" y="1" w="1" h="1" angle="0">)"
            R"(<label font="Sans" size="12">lost</label></shape>)"
            R"(<shape kind="rectangle" color="#000000ff" width="1" x="50" y="50" w="20" h="10" angle="0"/>)"
            // A linear shape with a label but too few points is dropped
            R"(<shape kind="line" color="#000000ff" width="1" heads="none none">)"
            R"(<label font="Sans" size="12">lonely</label></shape>)"));
    ASSERT_TRUE(doc);
    auto shapes = shapesOf(*doc);
    ASSERT_EQ(shapes.size(), 6U);
    ASSERT_NE(shapes[0]->getLabel(), nullptr);
    EXPECT_EQ(shapes[0]->getLabel()->getText(), "before");
    EXPECT_EQ(shapes[0]->getPoints().size(), 2U);
    ASSERT_NE(shapes[1]->getLabel(), nullptr);
    EXPECT_EQ(shapes[1]->getLabel()->getText(), "after");
    ASSERT_NE(shapes[2]->getLabel(), nullptr);
    EXPECT_EQ(shapes[2]->getLabel()->getText(), "closed");
    EXPECT_EQ(shapes[2]->getLabel()->getAlign(), TextAlignment::CENTER);
    EXPECT_EQ(shapes[3]->getLabel(), nullptr);
    EXPECT_EQ(shapes[4]->getLabel(), nullptr);
    EXPECT_EQ(shapes[5]->getLabel(), nullptr);
    // The labels were laid out on the final geometry
    const auto box = shapes[0]->getLabelBox();
    const auto& m = shapes[0]->getLabel()->getTransformation();
    EXPECT_NEAR(m.shift.x + box.wrapWidth / 2.0, box.centre.x, 1e-6);
    // The label of a line is wider than the label of nothing: it was laid out with a wrap width
    EXPECT_NEAR(shapes[0]->getLabel()->getWrap(), box.wrapWidth, 1e-9);
    // Only the unknown kind is reported: the label under it is skipped without complaint
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_NE(errors[0].find("hexagon"), std::string::npos) << errors[0];
}

TEST(ShapeFileFormat, LabelKeepsTheSavedFrameExactly) {
    // The frame a label forced is in the file: the loader keeps it, to the last digit and bit, even when it is a hair
    // too small for the text (a number is written with 8 digits), and the unfitted height is that frame height
    auto probe = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 10, 0}, Color(0x000000U), ShapeStyle{});
    probe->setLabel(makeLabel("one\ntwo"));
    const double fitted = probe->getFrame().height;
    ASSERT_GT(fitted, 10);

    auto frameOf = [](const std::string& h) {
        auto doc = load(writeXml(
                "shapes-label-frame.xopp",
                std::string{R"(<shape kind="rectangle" color="#000000ff" width="1" x="100" y="100" w="80" h=")"} + h +
                        R"(" angle="0"><label font="Sans" size="12" color="#000000ff">one
two</label></shape>)"));
        EXPECT_TRUE(doc);
        auto shapes = shapesOf(*doc);
        EXPECT_EQ(shapes.size(), 1U);
        return shapes.empty() ? xoj::shape::Frame{} : shapes[0]->getFrame();
    };
    auto fixed4 = [](double v) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%.4f", v);
        return std::string{buf};
    };

    // Taller than needed: untouched
    const auto tall = fixed4(fitted + 25.1234);
    EXPECT_EQ(frameOf(tall).height, std::stod(tall));
    // A hair too small (rounding): untouched
    const auto hair = fixed4(fitted - 0.0005);
    ASSERT_LT(std::stod(hair), fitted);
    const auto kept = frameOf(hair);
    EXPECT_EQ(kept.height, std::stod(hair));
    // Really too small: grows to fit
    EXPECT_NEAR(frameOf("10").height, fitted, 1e-9);

    // Frame height is preserved as saved
    auto doc = load(
            writeXml("shapes-label-unfitted.xopp",
                     R"(<shape kind="rectangle" color="#000000ff" width="1" x="100" y="100" w="80" h="90" angle="0">)"
                     R"(<label font="Sans" size="12" color="#000000ff">hi</label></shape>)"));
    ASSERT_TRUE(doc);
    auto shapes = shapesOf(*doc);
    ASSERT_EQ(shapes.size(), 1U);
    EXPECT_DOUBLE_EQ(shapes[0]->getFrame().height, 90);
}

TEST(ShapeFileFormat, SecondLabelIsIgnoredTheFirstIsKept) {
    auto doc = load(writeXml(
            "shapes-label-twice.xopp",
            R"(<shape kind="rectangle" color="#000000ff" width="1" x="100" y="100" w="80" h="40" angle="0">)"
            R"(<label font="Sans" size="12" color="#000000ff">first</label>)"
            R"(<label font="Serif" size="20" color="#ff0000ff">second</label></shape>)"
            // The second label has no text of its own: the first one is still kept as it is
            R"(<shape kind="line" color="#000000ff" width="1" heads="none none"><points>10 10 110 60</points>)"
            R"(<label font="Sans" size="12" color="#000000ff">one</label><label font="Serif" size="20"/></shape>)"));
    ASSERT_TRUE(doc);
    auto shapes = shapesOf(*doc);
    ASSERT_EQ(shapes.size(), 2U);
    ASSERT_NE(shapes[0]->getLabel(), nullptr);
    EXPECT_EQ(shapes[0]->getLabel()->getText(), "first");
    EXPECT_EQ(shapes[0]->getLabel()->getFontName(), "Sans");
    EXPECT_DOUBLE_EQ(shapes[0]->getLabel()->getFontSize(), 12);
    ASSERT_NE(shapes[1]->getLabel(), nullptr);
    EXPECT_EQ(shapes[1]->getLabel()->getText(), "one");
    EXPECT_EQ(shapes[1]->getLabel()->getFontName(), "Sans");
}

TEST(ShapeFileFormat, LabelWithUnusableFontKeepsTheDefault) {
    auto doc = load(
            writeXml("shapes-label-badfont.xopp",
                     R"(<shape kind="rectangle" color="#000000ff" width="1" x="100" y="100" w="80" h="40" angle="0">)"
                     R"(<label font="" size="1e9" color="#000000ff">hi</label></shape>)"));
    ASSERT_TRUE(doc);
    auto shapes = shapesOf(*doc);
    ASSERT_EQ(shapes.size(), 1U);
    ASSERT_NE(shapes[0]->getLabel(), nullptr);
    EXPECT_FALSE(shapes[0]->getLabel()->getFontName().empty());
    EXPECT_LE(shapes[0]->getLabel()->getFontSize(), 1000);
    EXPECT_DOUBLE_EQ(shapes[0]->getFrame().height, 40);
}

namespace {
std::string hex16(ShapeId id) {
    char buf[17];
    snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(id));
    return buf;
}
}  // namespace

TEST(ShapeFileFormat, BindingRoundTrips) {
    ShapeStyle st;
    st.corners = ShapeCorners::Sharp;
    auto a = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0.5}, Color(0xff0000U), st);
    auto b = Shape::makeClosed(ShapeKind::Ellipse, {{300, 220}, 60, 60, 0}, Color(0x0000ffU), ShapeStyle{});
    ShapeStyle das;
    das.startHead = ArrowHead::Triangle;
    das.endHead = ArrowHead::Arrow;
    auto both = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {1, 1}}, Color(0x000000U), das);
    both->setBinding(ShapeEnd::Start, {a->getId()});
    both->setBinding(ShapeEnd::End, {b->getId()});
    auto startOnly = Shape::makeLinear(ShapeKind::Line, {{500, 500}, {600, 400}}, Color(0x000000U), ShapeStyle{});
    startOnly->setBinding(ShapeEnd::Start, {b->getId()});
    auto endOnly = Shape::makeLinear(ShapeKind::Arrow, {{10, 400}, {20, 410}, {30, 420}}, Color(0x000000U), das);
    endOnly->setBinding(ShapeEnd::End, {a->getId()});
    const ShapeId idA = a->getId(), idB = b->getId();

    std::vector<std::unique_ptr<Shape>> shapes;
    shapes.push_back(std::move(a));
    shapes.push_back(std::move(b));
    shapes.push_back(std::move(both));
    shapes.push_back(std::move(startOnly));
    shapes.push_back(std::move(endOnly));
    auto doc = makeDoc(std::move(shapes));
    // The stored points are the last derived values
    Layer* layer = doc->getPage(0)->getSelectedLayer();
    xoj::shape::rerouteBindings(*layer, xoj::shape::LayerBindingTargets(*layer));
    auto orig = shapesOf(*doc);

    SaveHandler saver;
    auto path = tmpFile("shapes-binding-roundtrip.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);
    const std::string xml = readGzFile(path);
    EXPECT_NE(xml.find("start=\"" + hex16(idA) + "\""), std::string::npos) << xml;
    EXPECT_NE(xml.find("end=\"" + hex16(idB) + "\""), std::string::npos) << xml;

    auto loaded = load(path);
    ASSERT_TRUE(loaded);
    auto got = shapesOf(*loaded);
    ASSERT_EQ(got.size(), orig.size());
    for (size_t i = 0; i < orig.size(); ++i) {
        EXPECT_EQ(got[i]->getBinding(ShapeEnd::Start), orig[i]->getBinding(ShapeEnd::Start)) << i;
        EXPECT_EQ(got[i]->getBinding(ShapeEnd::End), orig[i]->getBinding(ShapeEnd::End)) << i;
        if (!orig[i]->isClosed()) {
            ASSERT_EQ(got[i]->getPoints().size(), orig[i]->getPoints().size());
            for (size_t k = 0; k < orig[i]->getPoints().size(); ++k) {
                EXPECT_NEAR(got[i]->getPoints()[k].x, orig[i]->getPoints()[k].x, 1e-4) << i << " " << k;
                EXPECT_NEAR(got[i]->getPoints()[k].y, orig[i]->getPoints()[k].y, 1e-4) << i << " " << k;
            }
        }
    }
    EXPECT_EQ(got[2]->getBinding(ShapeEnd::Start).target, idA);
    EXPECT_EQ(got[2]->getBinding(ShapeEnd::End).target, idB);
    EXPECT_EQ(got[3]->getBinding(ShapeEnd::End).target, 0U);
    EXPECT_EQ(got[4]->getBinding(ShapeEnd::Start).target, 0U);
}

TEST(ShapeFileFormat, BindingToMissingOrSelfDropped) {
    const std::string target =
            R"(<shape id="a2" kind="rectangle" color="#000000ff" width="2" corners="sharp" x="100" y="100" w="40" h="20" angle="0"/>)";
    const auto arrow = [](const std::string& id, const std::string& attrs) {
        return "<shape id=\"" + id + "\" kind=\"arrow\" color=\"#000000ff\" width=\"1\" heads=\"none arrow\" " + attrs +
               "><points>300 300 400 400</points></shape>";
    };
    auto doc = load(writeXml("shapes-binding-dropped.xopp",
                             target + arrow("b1", R"(start="ffff" end="a2")") +  // a missing id, and a good one
                                     arrow("b2", R"(start="b1" end="b2")") +  // a shape that is not closed, and itself
                                     arrow("b3", R"(start="a2" end="a2")") +  // the second end on the same target
                                     arrow("b4", R"(start="zz" end="")") +    // malformed
                                     "</layer><layer>" + arrow("b5", R"(start="a2")")  // a target on another layer
                             ));
    ASSERT_TRUE(doc);
    std::vector<const Shape*> shapes;
    for (const Layer* l: doc->getPage(0)->getLayersView()) {
        for (const Element* e: l->getElementsView()) {
            shapes.push_back(dynamic_cast<const Shape*>(e));
        }
    }
    ASSERT_EQ(shapes.size(), 6U);
    EXPECT_EQ(shapes[1]->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(shapes[1]->getBinding(ShapeEnd::End).target, 0xa2U);
    // The dropped end keeps its stored point, the bound one is derived from the target
    EXPECT_EQ(shapes[1]->getPoints()[0], P(300, 300));
    EXPECT_NE(shapes[1]->getPoints()[1], P(400, 400));
    EXPECT_LT(shapes[1]->getPoints()[1].x, 200.0);
    EXPECT_EQ(shapes[2]->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(shapes[2]->getBinding(ShapeEnd::End).target, 0U);
    EXPECT_EQ(shapes[3]->getBinding(ShapeEnd::Start).target, 0xa2U);
    EXPECT_EQ(shapes[3]->getBinding(ShapeEnd::End).target, 0U);
    EXPECT_EQ(shapes[4]->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(shapes[4]->getBinding(ShapeEnd::End).target, 0U);
    EXPECT_EQ(shapes[4]->getPoints()[0], P(300, 300));
    EXPECT_EQ(shapes[5]->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(shapes[5]->getPoints()[0], P(300, 300));
}

TEST(ShapeFileFormat, DormantNotWritten) {
    auto target = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 40, 20, 0}, Color(0x000000U), ShapeStyle{});
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{300, 300}, {400, 400}}, Color(0x000000U), ShapeStyle{});
    arrow->setBinding(ShapeEnd::Start, {target->getId()});
    arrow->setBinding(ShapeEnd::End, {0xdeadbeefU});  // its target is gone
    const ShapeId targetId = target->getId();
    std::vector<std::unique_ptr<Shape>> shapes;
    shapes.push_back(std::move(target));
    shapes.push_back(std::move(arrow));
    auto doc = makeDoc(std::move(shapes));
    SaveHandler saver;
    auto path = tmpFile("shapes-binding-dormant.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);
    const std::string xml = readGzFile(path);
    EXPECT_NE(xml.find("start=\"" + hex16(targetId) + "\""), std::string::npos) << xml;
    EXPECT_EQ(xml.find(" end=\""), std::string::npos) << xml;
    EXPECT_EQ(xml.find("deadbeef"), std::string::npos) << xml;

    // The binding is still in memory: only the file leaves it out
    EXPECT_EQ(shapesOf(*doc)[1]->getBinding(ShapeEnd::End).target, 0xdeadbeefU);
}

TEST(ShapeFileFormat, LoadsBoundFixtureShapes) {
    auto doc = load(GET_TESTFILE(u8"shapes-v7.xopp"));
    ASSERT_TRUE(doc);
    auto shapes = shapesOf(*doc);
    ASSERT_EQ(shapes.size(), 10U);
    // 0xa9 is bound to the rectangle 0xa1 and the diamond 0xa2; its stored points are stale and are derived on load
    EXPECT_EQ(shapes[8]->getBinding(ShapeEnd::Start).target, 0xa1U);
    EXPECT_EQ(shapes[8]->getBinding(ShapeEnd::End).target, 0xa2U);
    EXPECT_GT(shapes[8]->getPoints()[0].x, 100.0);
    // 0xaa: the start target does not exist, the end is bound to the ellipse 0xa3
    EXPECT_EQ(shapes[9]->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(shapes[9]->getBinding(ShapeEnd::End).target, 0xa3U);
    EXPECT_EQ(shapes[9]->getPoints()[0], P(400, 400));
}

TEST(ShapeFileFormat, OpacityZeroTargetNotSavedOrLoaded) {
    // Save: binding to an opacity-0 closed shape is treated as dormant and omitted from the XML
    ShapeStyle hiddenStyle;
    hiddenStyle.opacity = 0.0;
    auto hidden = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 40, 20, 0}, Color(0x000000U), hiddenStyle);
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{300, 300}, {400, 400}}, Color(0x000000U), ShapeStyle{});
    arrow->setBinding(ShapeEnd::Start, {hidden->getId()});
    std::vector<std::unique_ptr<Shape>> shapes;
    shapes.push_back(std::move(hidden));
    shapes.push_back(std::move(arrow));
    auto doc = makeDoc(std::move(shapes));
    SaveHandler saver;
    auto path = tmpFile("shapes-binding-opacity0.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);
    const std::string xml = readGzFile(path);
    EXPECT_EQ(xml.find(" start=\""), std::string::npos) << xml;

    // Load: binding referencing an opacity-0 closed shape is dropped and keeps its stored point
    auto loaded = load(writeXml(
            "shapes-binding-opacity0-load.xopp",
            R"(<shape id="a5" kind="rectangle" color="#000000ff" width="2" opacity="0" x="100" y="100" w="40" h="20" angle="0"/>)"
            R"(<shape id="b6" kind="arrow" color="#000000ff" width="1" heads="none arrow" start="a5"><points>300 300 400 400</points></shape>)"));
    ASSERT_TRUE(loaded);
    auto got = shapesOf(*loaded);
    ASSERT_EQ(got.size(), 2U);
    EXPECT_EQ(got[1]->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(got[1]->getPoints()[0], P(300, 300));
}

TEST(ShapeFileFormat, PathModeRoundTripsAndDefaultsToCurved) {
    ShapeStyle curved;
    curved.pathMode = PathMode::Curved;
    curved.endHead = ArrowHead::Arrow;
    ShapeStyle sharp;
    sharp.pathMode = PathMode::Sharp;
    std::vector<std::unique_ptr<Shape>> shapes;
    shapes.push_back(Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {50, 60}, {100, 0}}, Color(0x000000U), curved));
    shapes.push_back(
            Shape::makeLinear(ShapeKind::Line, {{0, 10}, {40, 80}, {90, 20}, {140, 70}}, Color(0x0000ffU), sharp));
    auto doc = makeDoc(std::move(shapes));

    SaveHandler saver;
    auto path = tmpFile("shapes-pathmode-roundtrip.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);
    const std::string xml = readGzFile(path);
    EXPECT_NE(xml.find("path=\"curved\""), std::string::npos) << xml;
    EXPECT_NE(xml.find("path=\"sharp\""), std::string::npos) << xml;

    auto loaded = load(path);
    ASSERT_TRUE(loaded);
    auto got = shapesOf(*loaded);
    ASSERT_EQ(got.size(), 2U);
    EXPECT_EQ(got[0]->getStyle().pathMode, PathMode::Curved);
    EXPECT_EQ(got[1]->getStyle().pathMode, PathMode::Sharp);

    // Missing path attribute defaults to Curved
    auto legacy = load(writeXml(
            "shapes-pathmode-default.xopp",
            R"(<shape kind="arrow" color="#000000ff" width="1" heads="none arrow"><points>0 0 50 50 100 0</points></shape>)"));
    ASSERT_TRUE(legacy);
    auto lgot = shapesOf(*legacy);
    ASSERT_EQ(lgot.size(), 1U);
    EXPECT_EQ(lgot[0]->getStyle().pathMode, PathMode::Curved);
}

TEST(ShapeFileFormat, SelfBindingThreePointRoundTripsTwoPointDropsDuplicate) {
    auto loaded = load(writeXml(
            "shapes-selfbind.xopp",
            R"(<shape id="a1" kind="rectangle" color="#000000ff" width="2" x="100" y="100" w="60" h="40" angle="0"/>)"
            R"(<shape id="b3" kind="arrow" color="#000000ff" width="1" heads="none arrow" path="curved" start="a1" end="a1"><points>100 100 180 20 100 100</points></shape>)"
            R"(<shape id="b2" kind="arrow" color="#000000ff" width="1" heads="none arrow" path="sharp" start="a1" end="a1"><points>300 300 400 400</points></shape>)"));
    ASSERT_TRUE(loaded);
    auto got = shapesOf(*loaded);
    ASSERT_EQ(got.size(), 3U);
    EXPECT_EQ(got[1]->getBinding(ShapeEnd::Start).target, 0xa1U);
    EXPECT_EQ(got[1]->getBinding(ShapeEnd::End).target, 0xa1U);
    EXPECT_EQ(got[2]->getBinding(ShapeEnd::Start).target, 0xa1U);
    EXPECT_EQ(got[2]->getBinding(ShapeEnd::End).target, 0U);

    SaveHandler saver;
    auto path = tmpFile("shapes-selfbind-save.xopp");
    saver.prepareSave(loaded.get(), path);
    saver.saveTo(path);
    auto reloaded = load(path);
    ASSERT_TRUE(reloaded);
    auto rgot = shapesOf(*reloaded);
    ASSERT_EQ(rgot.size(), 3U);
    EXPECT_EQ(rgot[1]->getBinding(ShapeEnd::Start).target, 0xa1U);
    EXPECT_EQ(rgot[1]->getBinding(ShapeEnd::End).target, 0xa1U);
}

TEST(ShapeFileFormat, TextBindingRoundTripsAndUnboundTextOmitsId) {
    auto doc = std::make_unique<Document>(nullptr);
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    auto* layer = page->getSelectedLayer();

    auto boundText = std::make_unique<Text>();
    boundText->setFont(XojFont("Sans", 14));
    boundText->setText("BoundNode");
    boundText->move(100, 100);
    const ShapeId boundTextId = boundText->getId();

    auto unboundText = std::make_unique<Text>();
    unboundText->setFont(XojFont("Sans", 14));
    unboundText->setText("FreeNote");
    unboundText->move(100, 300);

    auto targetBox = Shape::makeClosed(ShapeKind::Rectangle, {{350, 100}, 60, 40, 0}, Color(0x000000U), ShapeStyle{});
    const ShapeId boxId = targetBox->getId();

    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{150, 100}, {320, 100}}, Color(0x000000U), ShapeStyle{});
    arrow->setBinding(ShapeEnd::Start, {boundTextId});
    arrow->setBinding(ShapeEnd::End, {boxId});

    layer->addElement(xoj::test::writeTo(*layer), std::move(boundText));
    layer->addElement(xoj::test::writeTo(*layer), std::move(unboundText));
    layer->addElement(xoj::test::writeTo(*layer), std::move(targetBox));
    layer->addElement(xoj::test::writeTo(*layer), std::move(arrow));
    doc->addPage(xoj::test::writeTo(*doc), page);

    SaveHandler saver;
    auto path = tmpFile("shapes-text-bind-roundtrip.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);

    const std::string xml = readGzFile(path);
    // Bound text emits id=, unbound text does NOT emit id=
    const auto boundPos = xml.find("BoundNode");
    const auto unboundPos = xml.find("FreeNote");
    ASSERT_NE(boundPos, std::string::npos);
    ASSERT_NE(unboundPos, std::string::npos);
    const auto boundTagStart = xml.rfind("<text", boundPos);
    const auto unboundTagStart = xml.rfind("<text", unboundPos);
    ASSERT_NE(boundTagStart, std::string::npos);
    ASSERT_NE(unboundTagStart, std::string::npos);
    EXPECT_NE(xml.substr(boundTagStart, boundPos - boundTagStart).find("id=\""), std::string::npos) << xml;
    EXPECT_EQ(xml.substr(unboundTagStart, unboundPos - unboundTagStart).find("id=\""), std::string::npos) << xml;

    auto loaded = load(path);
    ASSERT_TRUE(loaded);
    const auto elems = loaded->getPage(0)->getSelectedLayer()->getElementsView();
    ASSERT_EQ(elems.size(), 4U);
    const auto* loadedText = dynamic_cast<const Text*>(elems[0]);
    const auto* loadedBox = dynamic_cast<const Shape*>(elems[2]);
    const auto* loadedArrow = dynamic_cast<const Shape*>(elems[3]);
    ASSERT_NE(loadedText, nullptr);
    ASSERT_NE(loadedBox, nullptr);
    ASSERT_NE(loadedArrow, nullptr);
    EXPECT_EQ(loadedText->getId(), boundTextId);
    EXPECT_EQ(loadedArrow->getBinding(ShapeEnd::Start).target, boundTextId);
    EXPECT_EQ(loadedArrow->getBinding(ShapeEnd::End).target, boxId);
}

TEST(ShapeFileFormat, AnchorRoundTripsAndOmitsWhenNullopt) {
    auto doc = std::make_unique<Document>(nullptr);
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    auto* layer = page->getSelectedLayer();

    auto boxA = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0x000000U), ShapeStyle{});
    auto boxB = Shape::makeClosed(ShapeKind::Rectangle, {{350, 100}, 80, 40, 0}, Color(0x000000U), ShapeStyle{});
    const ShapeId idA = boxA->getId();
    const ShapeId idB = boxB->getId();

    const P anchorA{1.0, -0.5};
    const P anchorB{-1.0, 0.25};
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{144, 90}, {306, 105}}, Color(0x000000U), ShapeStyle{});
    arrow->setBinding(ShapeEnd::Start, {idA, anchorA});
    arrow->setBinding(ShapeEnd::End, {idB, anchorB});

    // Second arrow without anchors must omit start-anchor / end-anchor attributes
    auto legacyArrow = Shape::makeLinear(ShapeKind::Arrow, {{144, 100}, {306, 100}}, Color(0x000000U), ShapeStyle{});
    legacyArrow->setBinding(ShapeEnd::Start, {idA});
    legacyArrow->setBinding(ShapeEnd::End, {idB});

    layer->addElement(xoj::test::writeTo(*layer), std::move(boxA));
    layer->addElement(xoj::test::writeTo(*layer), std::move(boxB));
    layer->addElement(xoj::test::writeTo(*layer), std::move(arrow));
    layer->addElement(xoj::test::writeTo(*layer), std::move(legacyArrow));
    doc->addPage(xoj::test::writeTo(*doc), page);

    SaveHandler saver;
    auto path = tmpFile("shapes-anchor-roundtrip.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);

    const std::string xml = readGzFile(path);
    EXPECT_NE(xml.find("start-anchor="), std::string::npos);
    EXPECT_NE(xml.find("end-anchor="), std::string::npos);

    auto loaded = load(path);
    ASSERT_TRUE(loaded);
    const auto shapes = shapesOf(*loaded);
    ASSERT_EQ(shapes.size(), 4U);
    ASSERT_TRUE(shapes[2]->getBinding(ShapeEnd::Start).anchor.has_value());
    ASSERT_TRUE(shapes[2]->getBinding(ShapeEnd::End).anchor.has_value());
    EXPECT_NEAR(shapes[2]->getBinding(ShapeEnd::Start).anchor->x, anchorA.x, TOL);
    EXPECT_NEAR(shapes[2]->getBinding(ShapeEnd::Start).anchor->y, anchorA.y, TOL);
    EXPECT_NEAR(shapes[2]->getBinding(ShapeEnd::End).anchor->x, anchorB.x, TOL);
    EXPECT_NEAR(shapes[2]->getBinding(ShapeEnd::End).anchor->y, anchorB.y, TOL);

    EXPECT_FALSE(shapes[3]->getBinding(ShapeEnd::Start).anchor.has_value());
    EXPECT_FALSE(shapes[3]->getBinding(ShapeEnd::End).anchor.has_value());
}

namespace {
std::string makeFormatTestPngBytes(int w, int h) {
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
    std::string out;
    cairo_surface_write_to_png_stream(
            surface.get(),
            [](void* closure, const unsigned char* data, unsigned int length) -> cairo_status_t {
                static_cast<std::string*>(closure)->append(reinterpret_cast<const char*>(data), length);
                return CAIRO_STATUS_SUCCESS;
            },
            &out);
    return out;
}
}  // namespace

TEST(ShapeFileFormat, TexImageAndImageBindingRoundTripAndOmitIdWhenUnbound) {
    const std::string png = makeFormatTestPngBytes(40, 24);

    auto doc = std::make_unique<Document>(nullptr);
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    auto* layer = page->getSelectedLayer();

    auto boundTex = std::make_unique<TexImage>();
    boundTex->setText("bound_tex");
    ASSERT_TRUE(boundTex->loadData(std::string(png)));
    boundTex->move(50, 50);
    const ShapeId boundTexId = boundTex->getId();

    auto unboundTex = std::make_unique<TexImage>();
    unboundTex->setText("free_tex");
    ASSERT_TRUE(unboundTex->loadData(std::string(png)));
    unboundTex->move(50, 150);

    auto boundImg = std::make_unique<Image>();
    boundImg->setImage(std::string(png));
    boundImg->setNaturalSize({40.0, 24.0});
    boundImg->move(250, 50);
    const ShapeId boundImgId = boundImg->getId();

    auto unboundImg = std::make_unique<Image>();
    unboundImg->setImage(std::string(png));
    unboundImg->setNaturalSize({40.0, 24.0});
    unboundImg->move(250, 150);

    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{94, 62}, {246, 62}}, Color(0x000000U), ShapeStyle{});
    arrow->setBinding(ShapeEnd::Start, {boundTexId});
    arrow->setBinding(ShapeEnd::End, {boundImgId});

    layer->addElement(xoj::test::writeTo(*layer), std::move(boundTex));
    layer->addElement(xoj::test::writeTo(*layer), std::move(unboundTex));
    layer->addElement(xoj::test::writeTo(*layer), std::move(boundImg));
    layer->addElement(xoj::test::writeTo(*layer), std::move(unboundImg));
    layer->addElement(xoj::test::writeTo(*layer), std::move(arrow));
    doc->addPage(xoj::test::writeTo(*doc), page);

    SaveHandler saver;
    auto path = tmpFile("shapes-tex-img-bind-roundtrip.xopp");
    saver.prepareSave(doc.get(), path);
    saver.saveTo(path);

    const std::string xml = readGzFile(path);
    EXPECT_NE(xml.find("id=\"" + hex16(boundTexId) + "\""), std::string::npos) << xml;
    EXPECT_NE(xml.find("id=\"" + hex16(boundImgId) + "\""), std::string::npos) << xml;

    // Unbound teximage and unbound image must not emit id=
    const auto unboundTexPos = xml.find("free_tex");
    ASSERT_NE(unboundTexPos, std::string::npos);
    const auto unboundTexTag = xml.rfind("<teximage", unboundTexPos);
    ASSERT_NE(unboundTexTag, std::string::npos);
    EXPECT_EQ(xml.substr(unboundTexTag, xml.find('>', unboundTexTag) - unboundTexTag).find("id=\""), std::string::npos);

    const auto img1Start = xml.find("<image");
    ASSERT_NE(img1Start, std::string::npos);
    const auto img2Start = xml.find("<image", img1Start + 6);
    ASSERT_NE(img2Start, std::string::npos);
    EXPECT_NE(xml.substr(img1Start, xml.find('>', img1Start) - img1Start).find("id=\""), std::string::npos);
    EXPECT_EQ(xml.substr(img2Start, xml.find('>', img2Start) - img2Start).find("id=\""), std::string::npos);

    auto loaded = load(path);
    ASSERT_TRUE(loaded);
    const auto elems = loaded->getPage(0)->getSelectedLayer()->getElementsView();
    ASSERT_EQ(elems.size(), 5U);
    const auto* lTex = dynamic_cast<const TexImage*>(elems[0]);
    const auto* lImg = dynamic_cast<const Image*>(elems[2]);
    const auto* lArrow = dynamic_cast<const Shape*>(elems[4]);
    ASSERT_NE(lTex, nullptr);
    ASSERT_NE(lImg, nullptr);
    ASSERT_NE(lArrow, nullptr);
    EXPECT_EQ(lTex->getId(), boundTexId);
    EXPECT_EQ(lImg->getId(), boundImgId);
    EXPECT_EQ(lArrow->getBinding(ShapeEnd::Start).target, boundTexId);
    EXPECT_EQ(lArrow->getBinding(ShapeEnd::End).target, boundImgId);
}

TEST(ShapeFileFormat, BinarySerializePreservesTexImageAndImageIds) {
    const std::string png = makeFormatTestPngBytes(16, 12);

    TexImage tex;
    tex.setText("y=mx+b");
    ASSERT_TRUE(tex.loadData(std::string(png)));
    const ShapeId texId = tex.getId();
    ASSERT_NE(texId, 0U);

    auto freeGString = [](GString* s) { g_string_free(s, TRUE); };

    ObjectOutputStream texOut(new BinObjectEncoding);
    tex.serialize(texOut);
    std::unique_ptr<GString, decltype(freeGString)> texBuf(texOut.stealData(), freeGString);
    ObjectInputStream texIn;
    ASSERT_TRUE(texIn.read(texBuf->str, static_cast<int>(texBuf->len)));
    TexImage texRestored;
    texRestored.readSerialized(texIn);
    EXPECT_EQ(texRestored.getId(), texId);

    Image img;
    img.setImage(std::string(png));
    img.setNaturalSize({16.0, 12.0});
    const ShapeId imgId = img.getId();
    ASSERT_NE(imgId, 0U);

    ObjectOutputStream imgOut(new BinObjectEncoding);
    img.serialize(imgOut);
    std::unique_ptr<GString, decltype(freeGString)> imgBuf(imgOut.stealData(), freeGString);
    ObjectInputStream imgIn;
    ASSERT_TRUE(imgIn.read(imgBuf->str, static_cast<int>(imgBuf->len)));
    Image imgRestored;
    imgRestored.readSerialized(imgIn);
    EXPECT_EQ(imgRestored.getId(), imgId);
}
