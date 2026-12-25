/*
 * Xournal++
 *
 * What gestures on a selection do to its elements: released and clicked away, against undo and redo, which applies one
 * gesture after the other, and against selecting again between the gestures
 *
 * @license GNU GPLv2 or later
 */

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
#include <zlib.h>

#include "control/tools/EditSelection.h"
#include "control/xojfile/SaveHandler.h"
#include "model/Font.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "undo/UndoRedoHandler.h"

#include "ToolFixture.h"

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
    /// What a shape which is at an angle to the box of the selection gets different today (see the test)
    bool undoLosesATiltedShape = false;
    bool orderMattersForATiltedShape = false;
};
const std::vector<Sequence>& sequences() {
    static const std::vector<Sequence> all = {
            {"move", {MOVE}},
            {"scale", {SCALE}},
            {"width", {WIDER}, true},
            {"mirror", {MIRROR}, true},
            {"rotate", {ROTATE}},
            {"width, height", {WIDER, TALLER}, true, true},
            {"narrower, wider", {NARROWER, WIDER}, true, true},
            {"rotate, scale", {ROTATE, SCALE}},
            {"rotate, width, height", {ROTATE, WIDER, TALLER}, true, true},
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
    bool tilted = false;  ///< a shape whose own angle is not the one of the box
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
             [] { return Shape::makeClosed(ShapeKind::Rectangle, {{260, 240}, 140, 60, 0.5}, Color(0x112233U), {}); },
             true},
            {"tilted rectangle with label",
             [] {
                 auto s = Shape::makeClosed(ShapeKind::Rectangle, {{260, 260}, 140, 90, 0.5}, Color(0x112233U), {});
                 s->setLabel(makeLabel(LONG_LABEL));
                 return s;
             },
             true},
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
        edit([&] { page->getSelectedLayer()->addElement(std::move(element)); });
        return raw;
    }

    /// The element alone on the page. An arrow gets a dot beside it: alone, it has no frame to resize
    std::vector<const Element*> prepare(const Kind& kind) {
        control->clearSelectionEndText();
        edit([&] { page->getSelectedLayer()->clearNoFree(); });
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
        std::sort(refs.begin(), refs.end());
        auto selection = SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, std::move(refs));
        EditSelection* raw = selection.get();
        xournal->setSelection(selection.release());
        return raw;
    }

    /// One drag of the pointer, in terms of the frame as it is now
    void perform(EditSelection* selection, const Gesture& g) {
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
        selection->mouseUp();
    }

    std::string savedXml() {
        const fs::path file = fs::path(g_get_tmp_dir()) / ("xoj-release-" + std::to_string(getpid()) + ".xopp");
        SaveHandler saver;
        control->getDocument()->lock_shared();
        saver.prepareSave(control->getDocument(), file);
        control->getDocument()->unlock_shared();
        saver.saveTo(file);
        std::string out;
        gzFile in = gzopen(file.string().c_str(), "rb");
        std::array<char, 4096> buffer{};
        for (int n; (n = gzread(in, buffer.data(), buffer.size())) > 0;) {
            out.append(buffer.data(), static_cast<size_t>(n));
        }
        gzclose(in);
        fs::remove(file);
        // Without the preview picture, which depends on when the page was drawn
        if (const auto start = out.find("<preview>"); start != std::string::npos) {
            out.erase(start, out.find("</preview>") - start);
        }
        return out;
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

// What applying the geometry at every release (instead of once, at the end of the selection) would change.
//
// A closed shape keeps a centre, a size and an angle: it cannot be sheared. Scaling it along axes which are not its
// own takes the nearest such frame (Shape::scaledFrame), so two scalings one after the other give another height than
// their product applied once. Today's "click away" applies the product; undo and redo apply one gesture after the
// other, and so would a selection applied at each release. Every other element keeps the exact affine transform.
TEST_F(SelectionReleaseGtk, clickingAwayAgainstUndoRedoAndAgainstSelectingAgain) {
    for (const Kind& kind: kinds()) {
        for (const Sequence& sequence: sequences()) {
            SCOPED_TRACE(std::string(kind.name) + ": " + sequence.name);
            const bool undoLoses = kind.tilted && sequence.undoLosesATiltedShape;
            const bool orderMatters = kind.tilted && sequence.orderMattersForATiltedShape;
            double largest = 0;

            // All gestures in one selection, then clicked away
            auto elements = prepare(kind);
            const Element* e = elements.front();
            const Numbers original = measure(*e);
            const auto restore = const_cast<Element*>(e)->rememberGeometry();
            EditSelection* selection = select(elements);
            for (const Gesture& g: sequence.gestures) {
                perform(selection, g);
            }
            control->clearSelectionEndText();
            const Numbers released = measure(*e);
            const std::string releasedXml = savedXml();

            // Undo and redo, one gesture at a time
            undoAll();
            std::string differs = differences(original, measure(*e), &largest);
            if (undoLoses) {
                EXPECT_GT(largest, 1.0) << "undo is exact now";
            } else {
                EXPECT_EQ(differs, "") << "undone";
            }
            redoAll();
            differs = differences(released, measure(*e), &largest);
            if (undoLoses) {
                EXPECT_GT(largest, 1.0) << "redo gives what was released now";
            } else {
                EXPECT_EQ(differs, "") << "redone";
                if (sequence.gestures.size() == 1) {
                    EXPECT_EQ(releasedXml, savedXml()) << "redone";
                }
            }

            // Each gesture applied by itself, one after the other, to the elements as they were
            undoAll();
            edit([&] { restore(); });
            redoAll();
            differs = differences(released, measure(*e), &largest);
            if (orderMatters) {
                EXPECT_GT(largest, 1.0) << "applying at each release changes nothing now";
            } else {
                EXPECT_EQ(differs, "") << "gesture by gesture";
            }

            // Clicked away and selected again after each gesture: the box is then upright, around what is there, so
            // with more than one gesture these are other gestures
            elements = prepare(kind);
            e = elements.front();
            for (const Gesture& g: sequence.gestures) {
                perform(select(elements), g);
                control->clearSelectionEndText();
            }
            differs = differences(released, measure(*e), &largest);
            if (sequence.gestures.size() == 1) {
                EXPECT_EQ(differs, "") << "selected again";
            }
        }
    }
}

}  // namespace
