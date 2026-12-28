/*
 * Xournal++
 *
 * Points of strokes and shapes which no page can hold ("nan", "inf", 1e100) do not get into a document
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include "control/xojfile/LoadHandler.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/Color.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/InputStreamException.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "filesystem.h"

namespace {
struct Loaded {
    std::vector<std::vector<Point>> strokes;
    std::vector<ElementPtr> shapes;
    size_t errors = 0;
    bool keepsItsFile = false;  ///< Saving writes to the same file
};

Loaded loadElement(const std::string& element) {
    const fs::path file = fs::path(g_get_tmp_dir()) / ("xoj-damaged-" + std::to_string(getpid()) + ".xopp");
    std::ofstream(file) << R"(<?xml version="1.0" standalone="no"?><xournal creator="xournalpp 1.3.0" fileversion="4">)"
                        << R"(<page width="595" height="842"><background type="solid" color="#ffffffff" style="plain"/>)"
                        << "<layer>" << element << "</layer></page></xournal>";
    std::vector<std::string> errors;
    LoadHandler handler(&errors);
    const auto doc = handler.loadDocument(file);
    fs::remove(file);
    Loaded result;
    result.errors = errors.size();
    if (doc) {
        result.keepsItsFile = !doc->getFilepath().empty();
        for (const Element* e: doc->getPage(0)->getLayersView()[0]->getElementsView()) {
            if (e->getType() == ELEMENT_SHAPE) {
                result.shapes.push_back(e->clone());
            } else {
                result.strokes.push_back(dynamic_cast<const Stroke&>(*e).getPointVector());
            }
        }
    }
    return result;
}

Loaded load(const std::string& width, const std::string& points) {
    return loadElement(R"(<stroke tool="pen" color="#000000ff" width=")" + width + "\">" + points + "</stroke>");
}

/// Copied and pasted
template <class T>
T pasted(const T& element) {
    ObjectOutputStream out(new BinObjectEncoding());
    element.serialize(out);
    GString* raw = out.stealData();
    const std::string data(raw->str, raw->len);
    g_string_free(raw, true);
    ObjectInputStream in;
    in.read(data.data(), data.size());
    T copy;
    copy.readSerialized(in);
    return copy;
}

const std::vector<double> BAD{std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(),
                              std::numeric_limits<double>::quiet_NaN(), 4.9e179, -1e13};
constexpr double NONE = Point::NO_PRESSURE;
using Strokes = std::vector<std::vector<Point>>;
}  // namespace

TEST(DamagedPoints, aFileLosesOnlyThePointsWhichAreDamaged) {
    for (const std::string bad: {"nan", "inf", "-inf", "1e100", "-1e13"}) {
        SCOPED_TRACE(bad);
        for (const std::string& pair: {bad + " 5", "5 " + bad, bad + " " + bad}) {
            SCOPED_TRACE(pair);
            // In the middle, the pressure of the others stays with them
            auto loaded = load("9 1 2 3", "10 10 " + pair + " 20 20 30 30");
            EXPECT_EQ(loaded.strokes, (Strokes{{{10, 10, 1}, {20, 20, 3}, {30, 30, NONE}}}));
            EXPECT_EQ(loaded.errors, 1U);
            EXPECT_FALSE(loaded.keepsItsFile);  // The file still has what was left out
            // At the end: the last point has no pressure
            loaded = load("9 1 2 3", "10 10 20 20 30 30 " + pair);
            EXPECT_EQ(loaded.strokes, (Strokes{{{10, 10, 1}, {20, 20, 2}, {30, 30, NONE}}}));
            // Without pressure
            loaded = load("9", pair + " 10 10 20 20");
            EXPECT_EQ(loaded.strokes, (Strokes{{{10, 10, NONE}, {20, 20, NONE}}}));
            // Too little left to draw
            EXPECT_TRUE(load("9 1", "10 10 " + pair).strokes.empty());
            EXPECT_TRUE(load("9 1", pair + " " + pair).strokes.empty());
            EXPECT_TRUE(load("9", pair + " " + pair).strokes.empty());
        }
    }
}

TEST(DamagedPoints, anEndlessPressureCountsAsNone) {
    EXPECT_EQ(load("9 1 inf 3 4", "10 10 20 20 30 30 40 40 50 50").strokes,
              (Strokes{{{10, 10, 1}, {20, 20, NONE}}, {{30, 30, 3}, {40, 40, 4}, {50, 50, NONE}}}));
}

TEST(DamagedPoints, goodPointsStay) {
    const auto loaded = load("9 1 2", "-1000 10 1e6 20 30 -1e12");
    EXPECT_EQ(loaded.strokes, (Strokes{{{-1000, 10, 1}, {1e6, 20, 2}, {30, -1e12, NONE}}}));
    EXPECT_EQ(loaded.errors, 0U);
    EXPECT_TRUE(loaded.keepsItsFile);
}

TEST(DamagedPoints, aFileLosesOnlyTheDamagedPointsOfALine) {
    const auto line = [](const std::string& points) {
        return loadElement(R"(<shape kind="line" color="#000000ff" width="1"><points>)" + points + "</points></shape>");
    };
    using P = xoj::util::Point<double>;
    const auto pointsOf = [](const Loaded& loaded) {
        return loaded.shapes.size() == 1 ? dynamic_cast<const Shape&>(*loaded.shapes[0]).getPoints() :
                                           std::vector<P>{};
    };
    EXPECT_EQ(pointsOf(line("10 10 20 20")), (std::vector<P>{{10, 10}, {20, 20}}));
    for (const std::string bad: {"nan", "inf", "-1e100"}) {
        SCOPED_TRACE(bad);
        const auto loaded = line("10 10 5 " + bad + " 20 20");
        EXPECT_EQ(pointsOf(loaded), (std::vector<P>{{10, 10}, {20, 20}}));
        EXPECT_EQ(loaded.errors, 1U);
        EXPECT_FALSE(loaded.keepsItsFile);
        EXPECT_TRUE(line("10 10 " + bad + " 20").shapes.empty());  // Too little left
    }
}

TEST(DamagedPoints, aFileLosesABoxWithADamagedFrame) {
    const std::vector<std::string> names{"x", "y", "w", "h", "angle"};
    const auto box = [&](const std::string& damaged, const std::string& value) {
        std::string element = R"(<shape kind="ellipse" color="#000000ff" width="1")";
        for (const auto& name: names) {
            element += " " + name + "=\"" + (name == damaged ? value : "3") + "\"";
        }
        return loadElement(element + "/>");
    };
    EXPECT_EQ(box("", "").shapes.size(), 1U);
    EXPECT_EQ(box("", "").errors, 0U);
    for (const auto& name: names) {
        SCOPED_TRACE(name);
        const auto loaded = box(name, "inf");
        EXPECT_TRUE(loaded.shapes.empty());
        EXPECT_EQ(loaded.errors, 1U);
        EXPECT_FALSE(loaded.keepsItsFile);
    }
    EXPECT_TRUE(box("w", "1e100").shapes.empty());
}

TEST(DamagedPoints, theClipboardRefusesThem) {
    const auto stroke = [](double x, double y) {
        Stroke s;
        s.setPointVector({{0, 0}, {x, y}, {10, 10}});
        return s;
    };
    const auto line = [](double x, double y) {
        return Shape::makeLinear(ShapeKind::Line, {{0, 0}, {x, y}}, Colors::black, {});
    };
    const auto box = [](double x, double width) {
        return Shape::makeClosed(ShapeKind::Ellipse, {{x, 5}, width, 5, 0}, Colors::black, {});
    };
    EXPECT_EQ(pasted(stroke(5, -5)).getPointCount(), 3U);
    EXPECT_EQ(pasted(*line(5, -5)).getPoints().size(), 2U);
    EXPECT_EQ(pasted(*box(5, 6)).getFrame().width, 6);
    for (const double bad: BAD) {
        SCOPED_TRACE(bad);
        EXPECT_THROW(pasted(stroke(bad, 5)), InputStreamException);
        EXPECT_THROW(pasted(stroke(5, bad)), InputStreamException);
        EXPECT_THROW(pasted(*line(bad, 5)), InputStreamException);
        EXPECT_THROW(pasted(*line(5, bad)), InputStreamException);
        EXPECT_THROW(pasted(*box(bad, 5)), InputStreamException);
        EXPECT_THROW(pasted(*box(5, bad)), InputStreamException);
    }
}
