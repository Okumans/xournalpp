/*
 * Xournal++
 *
 * Points of strokes and shapes which no page can hold ("nan", "inf", 1e100) do not get into a document
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include "control/settings/PageTemplateSettings.h"
#include "control/xojfile/ElementFormat.h"
#include "control/xojfile/LoadHandler.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Link.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "model/kinds/ElementKind.h"
#include "util/Color.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/InputStreamException.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "AllElementKinds.h"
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
    std::ofstream(file)
            << R"(<?xml version="1.0" standalone="no"?><xournal creator="xournalpp 1.3.0" fileversion="4">)"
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
        return loaded.shapes.size() == 1 ? dynamic_cast<const Shape&>(*loaded.shapes[0]).getPoints() : std::vector<P>{};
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

namespace {
/// What is left of an element of a file
struct Kept {
    size_t elements = 0;
    size_t errors = 0;
    bool keepsItsFile = false;
    double fontSize = 0;  ///< of a text or a link
    double wrap = Text::NO_WRAP;
};
Kept keptOf(const std::string& element) {
    const fs::path file = fs::path(g_get_tmp_dir()) / ("xoj-damaged-" + std::to_string(getpid()) + ".xopp");
    std::ofstream(file)
            << R"(<?xml version="1.0" standalone="no"?><xournal creator="xournalpp 1.3.0" fileversion="4">)"
            << R"(<page width="595" height="842"><background type="solid" color="#ffffffff" style="plain"/>)"
            << "<layer>" << element << "</layer></page></xournal>";
    std::vector<std::string> errors;
    LoadHandler handler(&errors);
    const auto doc = handler.loadDocument(file);
    fs::remove(file);
    Kept result;
    result.errors = errors.size();
    if (doc) {
        result.keepsItsFile = !doc->getFilepath().empty();
        const auto elements = doc->getPage(0)->getLayersView()[0]->getElementsView();
        result.elements = elements.size();
        if (result.elements == 1) {
            if (const auto* t = dynamic_cast<const Text*>(*elements.begin())) {
                result.fontSize = t->getFontSize();
                result.wrap = t->getWrap();
            } else if (const auto* l = dynamic_cast<const Link*>(*elements.begin())) {
                result.fontSize = l->getFont().getSize();
            }
        }
    }
    return result;
}

struct LoadedPage {
    double width = 0;
    double height = 0;
    bool hasName = false;
    size_t elements = 0;
    size_t errors = 0;
    bool keepsItsFile = false;
};
/// A file of one page with one text, `background` among the attributes of its background
LoadedPage loadPage(const std::string& width, const std::string& height, const std::string& background) {
    const fs::path file = fs::path(g_get_tmp_dir()) / ("xoj-damaged-page-" + std::to_string(getpid()) + ".xopp");
    std::ofstream(file) << R"(<?xml version="1.0" standalone="no"?><xournal creator="xournalpp 1.3.0" fileversion="4">)"
                        << "<page width=\"" << width << "\" height=\"" << height << "\"><background " << background
                        << R"(type="solid" color="#ffffffff" style="plain"/><layer>)"
                        << R"(<text font="Sans" size="12" x="10" y="20" color="#000000ff">words</text>)"
                        << "</layer></page></xournal>";
    std::vector<std::string> errors;
    const auto doc = LoadHandler(&errors).loadDocument(file);
    fs::remove(file);
    LoadedPage result;
    result.errors = errors.size();
    if (doc) {
        const auto page = doc->getPage(0);
        result.width = page->getWidth();
        result.height = page->getHeight();
        result.hasName = page->backgroundHasName();
        result.elements = page->getLayersView()[0]->getElementsView().size();
        result.keepsItsFile = !doc->getFilepath().empty();
    }
    return result;
}

const std::string PICTURE =
        "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAIAAAD91JpzAAAAEElEQVR42mPgOiEHRAwQCgAZ/gPBQzGw3QAAAABJRU5ErkJggg==";

/// `text` with the number at `at` (from 0) of those written as "{n}" replaced by `bad`, the others by n
std::string damaged(const std::string& text, int at, const std::string& bad) {
    std::string out;
    int n = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '{') {
            out += text[i];
            continue;
        }
        const size_t end = text.find('}', i);
        out += n++ == at ? bad : text.substr(i + 1, end - i - 1);
        i = end;
    }
    return out;
}
}  // namespace

TEST(DamagedPoints, aFileLosesAnElementWithADamagedPlaceOrSize) {
    const std::string matrix = R"(matrix="{1} {0} {0} {1} {10} {20}")";
    const std::string frame = R"(left="{10}" top="{20}" right="{30}" bottom="{40}")";
    const std::vector<std::string> elements{
            "<text font=\"Sans\" size=\"12\" wrap=\"100\" color=\"#000000ff\" " + matrix + ">a</text>",
            R"(<text font="Sans" size="12" color="#000000ff" x="{10}" y="{20}">a</text>)",
            "<image " + matrix + ">" + PICTURE + "</image>",
            "<image " + frame + ">" + PICTURE + "</image>",
            "<teximage text=\"x\" " + matrix + ">" + PICTURE + "</teximage>",
            "<teximage text=\"x\" " + frame + ">" + PICTURE + "</teximage>",
            "<link font=\"Sans\" size=\"12\" color=\"#000000ff\" " + matrix + ">a</link>",
            R"(<stroke tool="pen" color="#000000ff" width="{2}">10 10 20 20</stroke>)",
            R"(<shape kind="ellipse" color="#000000ff" width="{1}" x="10" y="10" w="5" h="5" angle="0"/>)",
            R"(<shape kind="line" color="#000000ff" width="{1}"><points>10 10 20 20</points></shape>)"};
    for (const auto& element: elements) {
        SCOPED_TRACE(element.substr(0, 90));
        const auto good = keptOf(damaged(element, -1, ""));
        EXPECT_EQ(good.elements, 1U);
        EXPECT_EQ(good.errors, 0U);
        EXPECT_TRUE(good.keepsItsFile);
        const auto numbers = std::count(element.begin(), element.end(), '{');
        for (int at = 0; at < numbers; ++at) {
            for (const std::string bad: {"nan", "inf", "1e100"}) {
                SCOPED_TRACE(bad + " at " + std::to_string(at));
                const auto kept = keptOf(damaged(element, at, bad));
                EXPECT_EQ(kept.elements, 0U);
                EXPECT_GE(kept.errors, 1U);
                EXPECT_FALSE(kept.keepsItsFile);
            }
        }
    }
}

/// What Pango cannot hold ("nan", 1e11), and what no text has (zero, a negative number): the words stay
TEST(DamagedPoints, aFileKeepsATextAndALinkWithADamagedSizeOrWrapWidth) {
    const std::string start = R"(<text font="Sans" x="10" y="20" color="#000000ff" )";
    for (const std::string bad: {"nan", "inf", "5e9", "-1e11", "-10", "0"}) {
        SCOPED_TRACE(bad);
        for (const std::string& element:
             {start + "size=\"" + bad + "\">words</text>", start + "size=\"12\" wrap=\"" + bad + "\">words</text>",
              "<link font=\"Sans\" size=\"" + bad + R"(" color="#000000ff" url="a" x="10" y="20">words</link>)"}) {
            SCOPED_TRACE(element);
            const Kept kept = keptOf(element);
            EXPECT_EQ(kept.elements, 1U);
            EXPECT_GE(kept.errors, 1U);
            EXPECT_FALSE(kept.keepsItsFile);
            EXPECT_EQ(kept.fontSize, 12);
            EXPECT_EQ(kept.wrap, Text::NO_WRAP);
        }
        // The word stays, without its style
        const auto styled = keptOf(start + "size=\"12\" styles=\"0-1:U2Fucw==:" + bad + "\">ab</text>");
        EXPECT_EQ(styled.elements, 1U);
    }
    // What is written for a text which is not wrapped is no damage
    const Kept unwrapped = keptOf(start + "size=\"12\" wrap=\"-1\">words</text>");
    EXPECT_EQ(unwrapped.errors, 0U);
    EXPECT_EQ(unwrapped.wrap, Text::NO_WRAP);
}

TEST(DamagedPoints, aFileKeepsAPageWithADamagedSize) {
    for (const std::string bad: {"nan", "inf", "0", "-100", "1e100"}) {
        SCOPED_TRACE(bad);
        for (const bool width: {true, false}) {
            const std::string w = width ? bad : "300", h = width ? "400" : bad;
            const LoadedPage loaded = loadPage(w, h, "");
            EXPECT_EQ(loaded.width, width ? 595.275591 : 300);
            EXPECT_EQ(loaded.height, width ? 400 : 841.889764);
            EXPECT_EQ(loaded.elements, 1U);
            EXPECT_GE(loaded.errors, 1U);
            EXPECT_FALSE(loaded.keepsItsFile);
        }
    }
}

TEST(DamagedPoints, anEmptyNameOfABackgroundIsNoName) {
    const LoadedPage loaded = loadPage("300", "400", R"(name="" )");
    EXPECT_EQ(loaded.width, 300);
    EXPECT_FALSE(loaded.hasName);
    EXPECT_EQ(loaded.elements, 1U);
    EXPECT_EQ(loaded.errors, 0U);
}

TEST(DamagedPoints, aPageTemplateWithAnUnusableSizeKeepsTheDefault) {
    const PageTemplateSettings defaults;
    for (const std::string bad: {"nan", "inf", "0", "-100", "1e100"}) {
        SCOPED_TRACE(bad);
        PageTemplateSettings model;
        ASSERT_TRUE(model.parse("xoj/template\nsize=" + bad + "x400\n"));
        EXPECT_EQ(model.getPageWidth(), defaults.getPageWidth());
        EXPECT_EQ(model.getPageHeight(), defaults.getPageHeight());
    }
}

TEST(DamagedPoints, theClipboardRefusesADamagedPlaceOrSize) {
    const auto paste = [](const Element& e) {
        ObjectOutputStream out(new BinObjectEncoding());
        e.serialize(out);
        GString* raw = out.stealData();
        const std::string data(raw->str, raw->len);
        g_string_free(raw, true);
        ObjectInputStream in;
        in.read(data.data(), data.size());
        const auto made = xoj::xojfile::findFormat(xoj::kinds::kindOf(e))->create();
        made->readSerialized(in);
    };
    xoj::test::AllKindsOptions options;
    for (const auto& original: xoj::test::allElementKinds(options)) {
        SCOPED_TRACE(std::string(xoj::kinds::kindOf(*original).id()));
        EXPECT_NO_THROW(paste(*original));
        for (const double bad: BAD) {
            SCOPED_TRACE(bad);
            const auto refused = [&](auto damage) {
                const auto e = original->clone();
                damage(*e);
                EXPECT_THROW(paste(*e), InputStreamException);
            };
            if (dynamic_cast<const RectangularElement*>(original.get())) {
                for (size_t at = 0; at < 6; ++at) {
                    SCOPED_TRACE(at);
                    refused([&](Element& e) {
                        auto& r = static_cast<RectangularElement&>(e);
                        auto m = r.getTransformation();
                        double* numbers[6] = {&m.xx, &m.yx, &m.xy, &m.yy, &m.shift.x, &m.shift.y};
                        *numbers[at] = bad;
                        r.setTransformation(m);
                    });
                }
            }
            if (dynamic_cast<const Text*>(original.get())) {
                refused([&](Element& e) { static_cast<Text&>(e).setWrap(bad); });
                refused([&](Element& e) { static_cast<Text&>(e).getFont().setSize(bad); });
            }
            if (dynamic_cast<const Link*>(original.get())) {
                refused([&](Element& e) { static_cast<Link&>(e).getFont().setSize(bad); });
            }
            if (dynamic_cast<const Stroke*>(original.get())) {
                refused([&](Element& e) { static_cast<Stroke&>(e).setWidth(bad); });
            }
        }
    }
}
