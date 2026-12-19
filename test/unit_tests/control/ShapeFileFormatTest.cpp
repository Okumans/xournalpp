#include <cmath>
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
#include "model/Layer.h"
#include "model/PageRef.h"
#include "model/Shape.h"
#include "model/StrokeStyle.h"
#include "model/XojPage.h"
#include "util/Color.h"
#include "util/PathUtil.h"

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
        layer->addElement(std::move(s));
    }
    doc->addPage(page);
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
    ASSERT_EQ(shapes.size(), 6U);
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
                     R"(<label font="Sans" size="12">hello <b>there</b></label>)"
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
