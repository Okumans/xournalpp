/*
 * Xournal++
 *
 * What gestures on a selection do to its elements: at each release, after clicking away, after undo and after redo
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

#include <cairo-pdf.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../../unit_tests/control/XoppXml.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/UndoRedoController.h"
#include "control/stylebar/StyleBarController.h"
#include "control/tools/EditSelection.h"
#include "control/toolstyle/StyleController.h"  // for StyleController
#include "control/xojfile/SaveHandler.h"
#include "model/DocumentWrite.h"
#include "model/Font.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/LinkTarget.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/Stroke.h"
#include "model/StrokeStyle.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "undo/UndoRedoHandler.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "ToolFixture.h"
#include "config.h"

namespace {

using Numbers = std::map<std::string, double>;

constexpr double PI = std::numbers::pi;

struct Gesture {
    CursorSelectionType type;
    double fx, fy;  ///< the handle, as a fraction of the frame
    double dx, dy;  ///< how far it is dragged, along the axes of the frame (a move: of the page)
    double angle;   ///< a rotation: by how much
};
constexpr Gesture MOVE{CURSOR_SELECTION_MOVE, 0, 0, 37.3, -21.7, 0};
constexpr Gesture SCALE{CURSOR_SELECTION_BOTTOM_RIGHT, 1, 1, 53.1, 31.9, 0};
constexpr Gesture WIDER{CURSOR_SELECTION_RIGHT, 1, .5, 61.7, 0, 0};
constexpr Gesture NARROWER{CURSOR_SELECTION_RIGHT, 1, .5, -47.3, 0, 0};
constexpr Gesture TALLER{CURSOR_SELECTION_BOTTOM, .5, 1, 0, 44.9, 0};
constexpr Gesture MIRROR{CURSOR_SELECTION_RIGHT, 1, .5, -330, 0, 0};
constexpr Gesture ROTATE{CURSOR_SELECTION_ROTATE, 0, 0, 0, 0, 0.55};
constexpr Gesture ROTATE_MORE{CURSOR_SELECTION_ROTATE, 0, 0, 0, 0, 0.41};

struct Sequence {
    const char* name;
    std::vector<Gesture> gestures;
};
const std::vector<Sequence>& sequences() {
    static const std::vector<Sequence> all = {
            {"move", {MOVE}},
            {"scale", {SCALE}},
            {"width", {WIDER}},
            {"mirror", {MIRROR}},
            {"rotate", {ROTATE}},
            {"width, height", {WIDER, TALLER}},
            {"narrower, wider", {NARROWER, WIDER}},
            {"rotate, scale", {ROTATE, SCALE}},
            {"rotate, width, height", {ROTATE, WIDER, TALLER}},
            {"all", {MOVE, SCALE, ROTATE, SCALE, ROTATE_MORE}},
    };
    return all;
}

std::unique_ptr<Text> makeLabel(const char* content) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", 12));
    t->setAlignment(TextAlignment::CENTER);
    t->setText(content);
    return t;
}

std::string pdfBytes() {
    std::string out;
    auto write = [](void* closure, const unsigned char* data, unsigned int length) {
        static_cast<std::string*>(closure)->append(reinterpret_cast<const char*>(data), length);
        return CAIRO_STATUS_SUCCESS;
    };
    cairo_surface_t* pdf = cairo_pdf_surface_create_for_stream(write, &out, 90, 40);
    cairo_t* cr = cairo_create(pdf);
    cairo_rectangle(cr, 5, 5, 80, 30);
    cairo_fill(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(pdf);
    return out;
}

std::string pngBytes() {
    std::string out;
    cairo_surface_t* img = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 100, 60);
    cairo_surface_write_to_png_stream(
            img,
            [](void* closure, const unsigned char* data, unsigned int length) {
                static_cast<std::string*>(closure)->append(reinterpret_cast<const char*>(data), length);
                return CAIRO_STATUS_SUCCESS;
            },
            &out);
    cairo_surface_destroy(img);
    return out;
}

const char* const LONG_LABEL = "a label long enough that it wraps onto several lines in its box";

struct Kind {
    const char* name;
    std::function<ElementPtr()> make;
};

const std::vector<Kind>& kinds() {
    static const std::vector<Kind> all = {
            {"stroke",
             [] {
                 auto s = std::make_unique<Stroke>();
                 s->setWidth(3);
                 s->addPoint(Point(200, 200, 2.0));
                 s->addPoint(Point(260, 230, 4.0));
                 s->addPoint(Point(310, 290, 3.0));
                 return s;
             }},
            {"text",
             [] {
                 auto t = std::make_unique<Text>();
                 t->setFont(XojFont("Sans", 12));
                 t->setText("two lines\nof text");
                 t->move(200, 200);
                 return t;
             }},
            {"wrapped text",
             [] {
                 auto t = std::make_unique<Text>();
                 t->setFont(XojFont("Sans", 12));
                 t->setWrap(110);
                 t->setText(LONG_LABEL);
                 t->move(200, 200);
                 return t;
             }},
            {"image",
             [] {
                 auto i = std::make_unique<Image>();
                 i->setImage(pngBytes());
                 i->move(200, 200);
                 return i;
             }},
            {"latex",
             [] {
                 auto t = std::make_unique<TexImage>();
                 t->loadData(pdfBytes());
                 t->move(200, 200);
                 return t;
             }},
            {"link",
             [] {
                 auto l = std::make_unique<Link>();
                 l->setText("a link to somewhere");
                 l->setFont(XojFont("Sans", 12));
                 l->move(200, 200);
                 return l;
             }},
            {"rectangle with label",
             [] {
                 auto s = Shape::makeClosed(ShapeKind::Rectangle, {{260, 240}, 140, 90, 0}, Color(0x112233U), {});
                 s->setLabel(makeLabel("short"));
                 return s;
             }},
            {"ellipse, wrapping label",
             [] {
                 auto s = Shape::makeClosed(ShapeKind::Ellipse, {{260, 240}, 150, 110, 0}, Color(0x112233U), {});
                 s->setLabel(makeLabel(LONG_LABEL));
                 return s;
             }},
            {"diamond, wrapping label",
             [] {
                 auto s = Shape::makeClosed(ShapeKind::Diamond, {{260, 260}, 180, 130, 0}, Color(0x112233U), {});
                 s->setLabel(makeLabel(LONG_LABEL));
                 return s;
             }},
            {"tilted rectangle",
             [] { return Shape::makeClosed(ShapeKind::Rectangle, {{260, 240}, 140, 60, 0.5}, Color(0x112233U), {}); }},
            {"tilted rectangle with label",
             [] {
                 auto s = Shape::makeClosed(ShapeKind::Rectangle, {{260, 260}, 140, 90, 0.5}, Color(0x112233U), {});
                 s->setLabel(makeLabel(LONG_LABEL));
                 return s;
             }},
            {"arrow with label",
             [] {
                 ShapeStyle style;
                 style.endHead = ArrowHead::Arrow;
                 auto s = Shape::makeLinear(ShapeKind::Arrow,
                                            std::vector<xoj::util::Point<double>>{{200, 220}, {330, 290}},
                                            Color(0x112233U), style);
                 s->setLabel(makeLabel(LONG_LABEL));
                 return s;
             }},
    };
    return all;
}

void addText(Numbers& n, const std::string& prefix, const Text& t) {
    n[prefix + "font size"] = t.getFontSize();
    n[prefix + "wrap"] = t.getWrap();
    n[prefix + "natural width"] = t.getNaturalSize().width;
    n[prefix + "natural height (lines)"] = t.getNaturalSize().height;
}

/// Everything the element keeps of its geometry, and what that looks like
Numbers measure(const Element& e) {
    Numbers n;
    const auto box = e.getBoundingBox();
    n["box x"] = box.x;
    n["box y"] = box.y;
    n["box width"] = box.width;
    n["box height"] = box.height;
    if (const auto* s = dynamic_cast<const Stroke*>(&e)) {
        n["stroke width"] = s->getWidth();
        for (size_t i = 0; i < s->getPointCount(); ++i) {
            const Point p = s->getPoint(i);
            const std::string at = "point " + std::to_string(i);
            n[at + " x"] = p.x;
            n[at + " y"] = p.y;
            n[at + " pressure"] = p.z;
        }
    } else if (const auto* shape = dynamic_cast<const Shape*>(&e)) {
        n["stroke width"] = shape->getStyle().width;
        if (shape->isClosed()) {
            const auto& f = shape->getFrame();
            n["centre x"] = f.centre.x;
            n["centre y"] = f.centre.y;
            n["width"] = f.width;
            n["height"] = f.height;
            n["angle"] = f.angle;
        } else {
            for (size_t i = 0; i < shape->getPoints().size(); ++i) {
                n["point " + std::to_string(i) + " x"] = shape->getPoints()[i].x;
                n["point " + std::to_string(i) + " y"] = shape->getPoints()[i].y;
            }
        }
        if (shape->getLabel()) {
            addText(n, "label ", *shape->getLabel());
        }
    } else if (const auto* r = dynamic_cast<const RectangularElement*>(&e)) {
        const auto& m = r->getTransformation();
        n["matrix xx"] = m.xx;
        n["matrix xy"] = m.xy;
        n["matrix yx"] = m.yx;
        n["matrix yy"] = m.yy;
        n["matrix x"] = m.shift.x;
        n["matrix y"] = m.shift.y;
        if (const auto* t = dynamic_cast<const Text*>(&e)) {
            addText(n, "", *t);
        }
    }
    return n;
}

/// The largest difference, and what differs in it; "" if nothing differs by more than 0.01
std::string differences(const Numbers& a, const Numbers& b, double* largest) {
    std::string out;
    *largest = 0;
    for (const auto& [name, value]: a) {
        const double other = b.count(name) ? b.at(name) : std::nan("");
        const double d = std::abs(value - other);
        *largest = std::max(*largest, std::isnan(d) ? 1e9 : d);
        if (!(d <= 0.01)) {
            char line[160];
            std::snprintf(line, sizeof(line), "%s%s %.3f/%.3f", out.empty() ? "" : "; ", name.c_str(), value, other);
            out += line;
        }
    }
    return out;
}

std::string differences(const Numbers& a, const Numbers& b) {
    double largest = 0;
    return differences(a, b, &largest);
}

/**
 * What clicking away gave when the geometry was applied only then: the transformation between the frame at the start
 * and the one at the end, applied once to the elements as they were. Written out here on its own, and run against the
 * program as it was before the geometry was applied at each release, which gave the same for every element and
 * sequence.
 */
class ClickedAway {
public:
    ClickedAway(const EditSelection& selection, const Element& e): original(e.clone()), start(selection.getRect()) {}

    ElementPtr with(const EditSelection& selection) const {
        const auto now = selection.getRect();
        const auto snapped = selection.getSnappedBounds();
        auto e = original->clone();
        e->move(now.x - start.x, now.y - start.y);
        if (now.width != start.width || now.height != start.height) {
            e->scale(now.x, now.y, now.width / start.width, now.height / start.height, 0, false);
        }
        e->rotate(snapped.x + snapped.width / 2, snapped.y + snapped.height / 2, selection.getRotation());
        return e;
    }

private:
    ElementPtr original;
    xoj::util::Rectangle<double> start;
};

class SelectionReleaseGtk: public ::testing::Test, protected ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        if (control) {
            control->clearSelectionEndText();
            tearDown();
        }
    }

    Element* add(ElementPtr element) {
        Element* raw = element.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(element)); });
        return raw;
    }

    /// The element alone on the page. An arrow gets a dot beside it: alone, it has no frame to resize
    std::vector<const Element*> prepare(const Kind& kind) {
        control->clearSelectionEndText();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });
        std::vector<const Element*> out{add(kind.make())};
        const auto* shape = dynamic_cast<const Shape*>(out.front());
        if (shape && !shape->isClosed()) {
            auto dot = std::make_unique<Stroke>();
            dot->setWidth(1);
            dot->addPoint(Point(190, 190));
            dot->addPoint(Point(191, 191));
            out.push_back(add(std::move(dot)));
        }
        control->getUndoRedoHandler()->clearContents();
        return out;
    }

    EditSelection* select(const std::vector<const Element*>& elements) {
        InsertionOrderRef refs;
        for (const Element* e: elements) {
            refs.emplace_back(e, page->getSelectedLayer()->indexOf(e));
        }
        EXPECT_TRUE(std::all_of(refs.begin(), refs.end(), [](const auto& ref) {
            return ref.pos != Element::InvalidIndex;
        })) << "not on the page";
        std::sort(refs.begin(), refs.end());
        auto selection = SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, std::move(refs));
        EditSelection* raw = selection.get();
        xournal->setSelection(selection.release());
        return raw;
    }

    /// One drag of the pointer, in terms of the frame as it is now
    void perform(EditSelection* selection, const Gesture& g, bool release = true) {
        const auto r = selection->getRect();
        const auto sb = selection->getSnappedBounds();
        const double z = control->getZoomControl()->getZoom();
        const double cx = sb.x + sb.width / 2, cy = sb.y + sb.height / 2;
        const double angle = selection->getRotation();
        const auto turned = [&](double x, double y) {
            return std::pair{(cx + (x - cx) * std::cos(angle) - (y - cy) * std::sin(angle)) * z,
                             (cy + (x - cx) * std::sin(angle) + (y - cy) * std::cos(angle)) * z};
        };
        std::pair<double, double> from, to;
        if (g.type == CURSOR_SELECTION_MOVE) {
            from = {cx * z, cy * z};
            to = {(cx + g.dx) * z, (cy + g.dy) * z};
        } else if (g.type == CURSOR_SELECTION_ROTATE) {
            from = turned(cx, cy - 100);
            to = {(cx + 100 * std::sin(angle + g.angle)) * z, (cy - 100 * std::cos(angle + g.angle)) * z};
        } else {
            from = turned(r.x + g.fx * r.width, r.y + g.fy * r.height);
            to = turned(r.x + g.fx * r.width + g.dx, r.y + g.fy * r.height + g.dy);
        }
        selection->mouseDown(g.type, from.first, from.second);
        selection->mouseMove(to.first, to.second, false, false, false);
        if (release) {
            selection->mouseUp();
        }
    }

    std::string savedXml() {
        const fs::path file = fs::path(g_get_tmp_dir()) / ("xoj-release-" + std::to_string(getpid()) + ".xopp");
        SaveHandler saver;
        control->getDocument()->lock_shared();
        saver.prepareSave(control->getDocument(), file);
        control->getDocument()->unlock_shared();
        saver.saveTo(file);
        const std::string xml = xoj::test::readXml(file);
        fs::remove(file);
        return xml;
    }

    void undoAll() {
        while (control->getUndoRedoHandler()->canUndo()) {
            control->getUndoRedoHandler()->undo();
        }
    }
    void redoAll() {
        while (control->getUndoRedoHandler()->canRedo()) {
            control->getUndoRedoHandler()->redo();
        }
    }
};

TEST_F(SelectionReleaseGtk, clickingAwayAppliesTheWholeTransformationOnce) {
    for (const Kind& kind: kinds()) {
        for (const Sequence& sequence: sequences()) {
            SCOPED_TRACE(std::string(kind.name) + ": " + sequence.name);
            const auto elements = prepare(kind);
            EditSelection* selection = select(elements);
            const ClickedAway expected(*selection, *elements.front());
            for (const Gesture& g: sequence.gestures) {
                perform(selection, g);
            }
            const Numbers wanted = measure(*expected.with(*selection));
            control->clearSelectionEndText();
            EXPECT_EQ(differences(wanted, measure(*elements.front())), "");
        }
    }
}

// Numbers of the program as it was, for shapes at an angle to the box: it is them that depend on how several resizes
// are put together (they cannot be sheared). No text, so the fonts do not matter.
TEST_F(SelectionReleaseGtk, aTiltedShapeIsResizedAsEver) {
    const Kind& tilted = *std::find_if(kinds().begin(), kinds().end(),
                                       [](const Kind& k) { return std::string(k.name) == "tilted rectangle"; });
    const std::map<std::string, double> heights = {{"width", 66.780},
                                                   {"width, height", 84.370},
                                                   {"narrower, wider", 61.429},
                                                   {"rotate, width, height", 84.370}};
    for (const Sequence& sequence: sequences()) {
        if (const auto height = heights.find(sequence.name); height != heights.end()) {
            SCOPED_TRACE(sequence.name);
            const auto elements = prepare(tilted);
            EditSelection* selection = select(elements);
            for (const Gesture& g: sequence.gestures) {
                perform(selection, g);
            }
            control->clearSelectionEndText();
            EXPECT_NEAR(static_cast<const Shape*>(elements.front())->getFrame().height, height->second, 0.01);
        }
    }
}

TEST_F(SelectionReleaseGtk, theElementsAreUpToDateAfterEachRelease) {
    for (const Kind& kind: kinds()) {
        for (const Sequence& sequence: sequences()) {
            SCOPED_TRACE(std::string(kind.name) + ": " + sequence.name);
            const auto elements = prepare(kind);
            EditSelection* selection = select(elements);
            const ClickedAway expected(*selection, *elements.front());
            for (const Gesture& g: sequence.gestures) {
                perform(selection, g);
                EXPECT_EQ(differences(measure(*expected.with(*selection)), measure(*elements.front())), "");
            }
            const std::string open = savedXml();
            control->clearSelectionEndText();
            EXPECT_EQ(savedXml(), open) << "clicking away changes something";
        }
    }
}

TEST_F(SelectionReleaseGtk, undoGivesTheStateBeforeAndRedoWhatWasReleased) {
    for (const Kind& kind: kinds()) {
        for (const Sequence& sequence: sequences()) {
            SCOPED_TRACE(std::string(kind.name) + ": " + sequence.name);
            const auto elements = prepare(kind);
            const Element* e = elements.front();
            std::vector<Numbers> states{measure(*e)};
            std::vector<std::string> saved{savedXml()};
            EditSelection* selection = select(elements);
            const ClickedAway expected(*selection, *e);
            for (const Gesture& g: sequence.gestures) {
                perform(selection, g);
                states.push_back(measure(*expected.with(*selection)));
                saved.push_back(savedXml());
            }
            control->clearSelectionEndText();

            auto* undoRedo = control->getUndoRedoHandler();
            for (int round = 0; round < 2; ++round) {
                for (size_t i = sequence.gestures.size(); i-- > 0;) {
                    ASSERT_TRUE(undoRedo->canUndo());
                    undoRedo->undo();
                    EXPECT_EQ(differences(states[i], measure(*e)), "") << "undone to " << i << ", round " << round;
                }
                EXPECT_FALSE(undoRedo->canUndo()) << "more than one step for a gesture";
                EXPECT_EQ(savedXml(), saved.front()) << "undone, round " << round;
                for (size_t i = 1; i <= sequence.gestures.size(); ++i) {
                    ASSERT_TRUE(undoRedo->canRedo());
                    undoRedo->redo();
                    EXPECT_EQ(savedXml(), saved[i]) << "redone to " << i << ", round " << round;
                }
            }
        }
    }
}

TEST_F(SelectionReleaseGtk, aGestureAfterUndoInTheMiddleOfASelection) {
    for (const Kind& kind: kinds()) {
        SCOPED_TRACE(kind.name);
        auto elements = prepare(kind);
        const Element* e = elements.front();
        const std::string original = savedXml();
        EditSelection* selection = select(elements);
        perform(selection, WIDER);
        const std::string wider = savedXml();
        perform(selection, ROTATE);
        perform(selection, TALLER);
        UndoRedoController::undo(control.get());
        UndoRedoController::undo(control.get());
        EXPECT_EQ(savedXml(), wider);

        selection = xournal->getSelection();
        ASSERT_NE(selection, nullptr);
        const ClickedAway expected(*selection, *e);
        perform(selection, NARROWER);
        perform(selection, TALLER);
        const Numbers wanted = measure(*expected.with(*selection));
        control->clearSelectionEndText();
        EXPECT_EQ(differences(wanted, measure(*e)), "");
        EXPECT_FALSE(control->getUndoRedoHandler()->canRedo());
        undoAll();
        EXPECT_EQ(savedXml(), original);
    }
}

TEST_F(SelectionReleaseGtk, manySmallGesturesAndBackGiveTheStart) {
    for (const Kind& kind: kinds()) {
        SCOPED_TRACE(kind.name);
        const auto elements = prepare(kind);
        const Numbers original = measure(*elements.front());
        EditSelection* selection = select(elements);
        for (const double sign: {1.0, -1.0}) {
            for (int i = 0; i < 100; ++i) {
                perform(selection, {CURSOR_SELECTION_MOVE, 0, 0, sign * 0.37, sign * -0.23, 0});
                perform(selection, {CURSOR_SELECTION_ROTATE, 0, 0, 0, 0, sign * 0.013});
            }
        }
        control->clearSelectionEndText();
        EXPECT_EQ(differences(original, measure(*elements.front())), "");
    }
}

TEST_F(SelectionReleaseGtk, arrowsFollowTheShapeTheyAreBoundTo) {
    for (const bool together: {false, true}) {
        SCOPED_TRACE(together ? "arrow selected too" : "arrow outside the selection");
        control->clearSelectionEndText();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });
        auto* box = static_cast<Shape*>(
                add(Shape::makeClosed(ShapeKind::Rectangle, {{260, 240}, 140, 60, 0.5}, Color(0x112233U), {})));
        auto linear = Shape::makeLinear(ShapeKind::Arrow, std::vector<xoj::util::Point<double>>{{500, 420}, {330, 290}},
                                        Color(0x112233U), {});
        linear->setBinding(ShapeEnd::End, {box->getId()});
        auto* arrow = static_cast<Shape*>(add(std::move(linear)));
        edit([&] {
            Layer& layer = *page->getSelectedLayer();
            xoj::shape::rerouteBindings(layer, xoj::shape::LayerBindingTargets(layer));
        });
        control->getUndoRedoHandler()->clearContents();
        const auto expectBound = [&](const char* when) {
            const auto wanted = xoj::shape::boundPoint(*box, arrow->getPoints().front());
            EXPECT_NEAR(arrow->getPoints().back().x, wanted.x, 0.01) << when;
            EXPECT_NEAR(arrow->getPoints().back().y, wanted.y, 0.01) << when;
        };
        const auto original = arrow->getPoints();
        const std::string originalXml = savedXml();

        EditSelection* selection =
                select(together ? std::vector<const Element*>{box, arrow} : std::vector<const Element*>{box});
        for (const Gesture& g: {ROTATE, WIDER, MOVE, TALLER}) {
            perform(selection, g);
            if (!together) {
                expectBound("released");
                EXPECT_EQ(arrow->getPoints().front(), original.front());
            }
        }
        control->clearSelectionEndText();
        expectBound("clicked away");
        const std::string released = savedXml();
        EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());

        undoAll();
        expectBound("undone");
        EXPECT_EQ(savedXml(), originalXml);
        redoAll();
        expectBound("redone");
        EXPECT_EQ(savedXml(), released);
    }
}

// Whatever changes the elements between two gestures stays: the next release does not take it back
TEST_F(SelectionReleaseGtk, aChangeBetweenTwoGesturesStays) {
    const auto sel = [this] { return xournal->getSelection(); };
    const std::vector<std::pair<const char*, std::function<void()>>> changes = {
            {"colour", [&] { control->getUndoRedoHandler()->addUndoAction(sel()->setColor(Color(0xff00aa11U))); }},
            {"size", [&] { control->getStyleController().setToolSize(TOOL_SIZE_VERY_THICK); }},
            {"fill", [&] { control->getStyleController().setFill(true); }},
            {"line style", [&] { control->getStyleController().setLineStyle("dash"); }},
            {"font", [&] { control->getStyleController().fontChanged(XojFont("Serif", 21)); }},
            {"text size", [&] { control->getUndoRedoHandler()->addUndoAction(sel()->setTextFontSize(19)); }},
            {"style bar",
             [&] {
                 xoj::stylebar::StyleEdit change;
                 change.width = 6.5;
                 change.fontSize = 17;
                 change.lineStyle = StrokeStyle::parseStyle("dot");
                 control->getStyleBarController()->apply(change);
             }},
            {"arrange", [&] { control->reorderSelection(EditSelection::OrderChange::SendToBack); }},
            {"link", [&] { sel()->setLink(std::make_shared<UrlTarget>("https://example.invalid/")); }},
            {"undo", [&] { UndoRedoController::undo(control.get()); }},
            {"undo and redo",
             [&] {
                 UndoRedoController::undo(control.get());
                 UndoRedoController::redo(control.get());
             }},
            {"duplicate", [&] { sel()->copySelection(); }},
            {"bold", [&] { control->getUndoRedoHandler()->addUndoAction(sel()->setTextBold(true)); }},
            {"somebody else",
             [&] {
                 edit([&] {
                     const_cast<Element*>(*sel()->getElementsView().begin())->scale(220, 220, 1.5, 1.5, 0, false);
                 });
             }},
    };
    for (const Kind& kind: kinds()) {
        for (const auto& [name, change]: changes) {
            SCOPED_TRACE(std::string(kind.name) + ", " + name);
            select(prepare(kind));
            perform(sel(), ROTATE);
            perform(sel(), SCALE);
            change();
            const Element* e = *sel()->getElementsView().begin();
            const auto wanted = e->clone();
            const auto snapped = sel()->getSnappedBounds();
            const double angle = sel()->getRotation();
            perform(sel(), ROTATE_MORE);
            wanted->rotate(snapped.x + snapped.width / 2, snapped.y + snapped.height / 2, sel()->getRotation() - angle);
            EXPECT_EQ(differences(measure(*wanted), measure(*e)), "");
            EXPECT_EQ(e->getColor(), wanted->getColor());
            EXPECT_EQ(e->getLink(), wanted->getLink());
            if (const auto* s = dynamic_cast<const Stroke*>(e)) {
                EXPECT_EQ(s->getLineStyle(), static_cast<const Stroke&>(*wanted).getLineStyle());
                EXPECT_EQ(s->getFill(), static_cast<const Stroke&>(*wanted).getFill());
            } else if (const auto* shape = dynamic_cast<const Shape*>(e)) {
                EXPECT_EQ(shape->getStyle(), static_cast<const Shape&>(*wanted).getStyle());
            }
            // A resize as well: its frame starts where the elements are
            const auto start = sel()->getRect();
            perform(sel(), SCALE);
            const double factor = sel()->getRect().width / start.width;
            if (const auto* s = dynamic_cast<const Stroke*>(e)) {
                EXPECT_NEAR(s->getWidth(), static_cast<const Stroke&>(*wanted).getWidth() * factor, 0.01);
            } else if (const auto* shape = dynamic_cast<const Shape*>(e)) {
                EXPECT_NEAR(shape->getStyle().width, static_cast<const Shape&>(*wanted).getStyle().width * factor,
                            0.01);
            }
        }
    }
}

// The colour is not geometry: a tilted shape still gets what both resizes give together
TEST_F(SelectionReleaseGtk, aColourBetweenTwoResizesChangesNothingOfTheGeometry) {
    for (const Kind& kind: kinds()) {
        SCOPED_TRACE(kind.name);
        const auto elements = prepare(kind);
        EditSelection* selection = select(elements);
        const ClickedAway expected(*selection, *elements.front());
        perform(selection, WIDER);
        control->getUndoRedoHandler()->addUndoAction(selection->setColor(Color(0xff00aa11U)));
        control->reorderSelection(EditSelection::OrderChange::BringToFront);
        perform(selection, TALLER);
        EXPECT_EQ(differences(measure(*expected.with(*selection)), measure(*elements.front())), "");
    }
}

TEST_F(SelectionReleaseGtk, draggedToAnotherPageBetweenTwoGestures) {
    control->getPageBackgroundChangeController()->insertNewPage(1, false);
    pump();
    control->getScrollHandler()->scrollToPage(size_t{0});
    pump();
    const PageRef other = control->getDocument()->getPage(1);
    for (const Kind& kind: kinds()) {
        SCOPED_TRACE(kind.name);
        view = xournal->getViewFor(0);
        control->firePageSelected(size_t{0});
        const auto elements = prepare(kind);
        const Element* e = elements.front();
        const std::string original = savedXml();
        EditSelection* selection = select(elements);
        const ClickedAway expected(*selection, *e);
        perform(selection, ROTATE);
        perform(selection, WIDER);
        const auto offset = xournal->getViewFor(1)->getPixelPosition() - view->getPixelPosition();
        const double z = control->getZoomControl()->getZoom();
        perform(selection, {CURSOR_SELECTION_MOVE, 0, 0, offset.x / z + 12.3, offset.y / z + 4.5, 0});
        ASSERT_EQ(selection->getView(), xournal->getViewFor(1));
        perform(selection, TALLER);
        const Numbers wanted = measure(*expected.with(*selection));
        control->clearSelectionEndText();
        EXPECT_NE(other->getSelectedLayer()->indexOf(e), Element::InvalidIndex);
        EXPECT_EQ(differences(wanted, measure(*e)), "");
        const std::string released = savedXml();

        undoAll();
        EXPECT_NE(page->getSelectedLayer()->indexOf(e), Element::InvalidIndex);
        EXPECT_EQ(savedXml(), original);
        redoAll();
        EXPECT_EQ(savedXml(), released);
        undoAll();
    }
}

TEST_F(SelectionReleaseGtk, saveEscapeAndCloseDuringAGesture) {
    for (const Kind& kind: kinds()) {
        for (const Gesture& g: {MOVE, WIDER, TALLER, SCALE, ROTATE_MORE}) {
            SCOPED_TRACE(std::string(kind.name) + ", " + std::to_string(g.type));
            const auto elements = prepare(kind);
            EditSelection* selection = select(elements);
            perform(selection, ROTATE);
            perform(selection, WIDER);
            const std::string before = savedXml();
            const auto rect = selection->getRect();

            perform(selection, g, false);
            EXPECT_EQ(savedXml(), before) << "a gesture changes the document at its release";
            EXPECT_TRUE(selection->cancelDrag());
            EXPECT_EQ(savedXml(), before) << "cancelled";
            EXPECT_EQ(selection->getRect(), rect);

            perform(selection, g);
            EXPECT_NE(savedXml(), before);
            control->clearSelectionEndText();
            control->getUndoRedoHandler()->undo();
            EXPECT_EQ(savedXml(), before) << "undone";
            perform(select(elements), g, false);
            control->clearSelectionEndText();  // as closing the document does
            EXPECT_EQ(savedXml(), before) << "closed";
        }
    }
}

TEST_F(SelectionReleaseGtk, undoAfterDeletingAMovedSelection) {
    for (const Kind& kind: kinds()) {
        SCOPED_TRACE(kind.name);
        const auto elements = prepare(kind);
        const std::string original = savedXml();
        EditSelection* selection = select(elements);
        perform(selection, ROTATE);
        perform(selection, MOVE);
        const std::string released = savedXml();
        control->deleteSelection();
        control->getUndoRedoHandler()->undo();
        EXPECT_EQ(savedXml(), released);
        undoAll();
        EXPECT_EQ(savedXml(), original);
    }
}

TEST_F(SelectionReleaseGtk, copyAndPasteOfATurnedAndResizedSelection) {
    for (const Kind& kind: kinds()) {
        SCOPED_TRACE(kind.name);
        EditSelection* selection = select(prepare(kind));
        for (const Gesture& g: {MOVE, WIDER, ROTATE, TALLER}) {
            perform(selection, g);
        }
        Numbers copied = measure(**selection->getElementsView().begin());

        ObjectOutputStream out(new BinObjectEncoding());
        out.writeString(PROJECT_STRING);
        selection->serialize(out);
        GString* data = out.stealData();
        ObjectInputStream in;
        ASSERT_TRUE(in.read(data->str, data->len));
        control->getUndoRedoHandler()->clearContents();
        static_cast<ClipboardListener*>(control.get())->clipboardPasteXournal(in);
        g_string_free(data, true);

        // The same somewhere else
        EditSelection* pasted = xournal->getSelection();
        const Numbers found = measure(**pasted->getElementsView().begin());
        const double dx = found.at("box x") - copied.at("box x"), dy = found.at("box y") - copied.at("box y");
        for (auto& [name, value]: copied) {
            if (name.ends_with(" x")) {
                value += dx;
            } else if (name.ends_with(" y")) {
                value += dy;
            }
        }
        EXPECT_EQ(differences(copied, found), "");
        const std::string open = savedXml();
        control->clearSelectionEndText();
        EXPECT_EQ(savedXml(), open);
        control->getUndoRedoHandler()->undo();
        EXPECT_FALSE(control->getUndoRedoHandler()->canUndo()) << "pasting is one step";
    }
}

TEST_F(SelectionReleaseGtk, theCopiedPictureIsTurnedToo) {
    const Kind& rectangle = *std::find_if(kinds().begin(), kinds().end(),
                                          [](const Kind& k) { return std::string(k.name) == "rectangle with label"; });
    EditSelection* selection = select(prepare(rectangle));
    perform(selection, WIDER);
    perform(selection, {CURSOR_SELECTION_ROTATE, 0, 0, 0, 0, PI / 2});
    ASSERT_TRUE(control->copy());

    GdkTexture* texture = nullptr;
    bool done = false;
    auto result = std::pair(&texture, &done);
    gdk_clipboard_read_texture_async(
            gtk_widget_get_clipboard(xournal->getWidget()), nullptr,
            +[](GObject* source, GAsyncResult* res, gpointer data) {
                auto* out = static_cast<decltype(result)*>(data);
                *out->first = gdk_clipboard_read_texture_finish(GDK_CLIPBOARD(source), res, nullptr);
                *out->second = true;
            },
            &result);
    while (!done) {
        g_main_context_iteration(nullptr, true);
    }
    ASSERT_NE(texture, nullptr);
    const auto rect = selection->getRect();
    EXPECT_NEAR(static_cast<double>(gdk_texture_get_width(texture)) / gdk_texture_get_height(texture),
                rect.height / rect.width, 0.02);
    g_object_unref(texture);
}

TEST_F(SelectionReleaseGtk, droppedBesideThePagesItGoesBackWhereTheDragStarted) {
    const auto elements = prepare(kinds().front());
    EditSelection* selection = select(elements);
    perform(selection, ROTATE);
    perform(selection, MOVE);
    const std::string before = savedXml();
    const auto rect = selection->getRect();
    perform(selection, {CURSOR_SELECTION_MOVE, 0, 0, 5000, 5000, 0});
    EXPECT_EQ(selection->getRect(), rect);
    EXPECT_EQ(savedXml(), before);
    control->clearSelectionEndText();
    EXPECT_EQ(savedXml(), before);
    control->getUndoRedoHandler()->undo();
    control->getUndoRedoHandler()->undo();
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo()) << "nothing happened that could be undone";
}

}  // namespace
