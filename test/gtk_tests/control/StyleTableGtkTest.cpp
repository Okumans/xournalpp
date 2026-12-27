/*
 * Xournal++
 *
 * What the style commands and the tool commands do, as tables: each style command with nothing selected, a selection of
 * each sort and a text being typed; and each change of the tool while something is selected, typed or drawn.
 *
 * The commands are given as the menu, the toolbar and the style bar give them. A cell holds what differs afterwards.
 * XOJ_PRINT_TABLE=1 prints the cells as they come out, to be pasted below after an intended change.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/stylebar/StyleBarController.h"
#include "control/tools/TextEditor.h"
#include "model/LineStyle.h"
#include "model/Shape.h"
#include "model/StrokeStyle.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "undo/UndoRedoHandler.h"

#include "ToolFixture.h"

namespace {

using Values = std::map<std::string, std::string>;
using xoj::stylebar::StyleEdit;

std::string hex(Color c) {
    char buf[16];
    g_snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(static_cast<uint32_t>(c)));
    return buf;
}

std::string num(double v) {
    char buf[32];
    g_snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

/// What differs from `before`: " key=value" for each, in the order of the keys
std::string diff(const Values& before, const Values& after) {
    std::string out;
    for (const auto& [key, value]: after) {
        const auto it = before.find(key);
        if (it == before.end() || it->second != value) {
            out += " " + key + "=" + value;
        }
    }
    for (const auto& [key, value]: before) {
        if (!after.count(key)) {
            out += " -" + key;
        }
    }
    return out;
}

struct Cell {
    const char* row;
    const char* column;
    const char* expected;
};

/// Compares the cells which came out with the table, or prints them
void check(const std::vector<std::pair<std::string, std::string>>& got, const std::vector<Cell>& table) {
    std::map<std::string, std::string> expected;
    for (const Cell& c: table) {
        expected[std::string(c.row) + " / " + c.column] = c.expected;
    }
    if (std::getenv("XOJ_PRINT_TABLE")) {
        for (const auto& [name, value]: got) {
            const auto slash = name.find(" / ");
            std::printf("CELL    {\"%s\", \"%s\",\nCELL     \"%s\"},\n", name.substr(0, slash).c_str(),
                        name.substr(slash + 3).c_str(), value.c_str());
        }
    }
    EXPECT_EQ(got.size(), expected.size());
    for (const auto& [name, value]: got) {
        EXPECT_EQ(value, expected[name]) << name;
    }
}

class StyleTableGtk: public ::testing::Test, protected ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
    }
    void TearDown() override { finish(); }

    void finish() {
        if (control) {
            control->clearSelectionEndText();
            tearDown();
        }
    }

    /// A new window with a pen stroke, a rectangle and a text on the page
    void begin() {
        finish();
        setUp();
        auto s = std::make_unique<Stroke>();
        s->setToolType(StrokeTool::PEN);
        s->setWidth(1.41);
        s->setColor(Color(0xff000000U));
        s->addPoint(Point(80, 100));
        s->addPoint(Point(200, 130));
        stroke = s.get();
        auto r = Shape::makeClosed(ShapeKind::Rectangle, {{360, 140}, 100, 60, 0}, Color(0xff000000U), {});
        shape = r.get();
        auto t = std::make_unique<Text>();
        t->setFont(XojFont("Sans", 12));
        t->setText("hello");
        t->setColor(Color(0xff000000U));
        t->move(100, 300);
        text = t.get();
        edit([&](const DocumentWrite& write) {
            Layer* layer = page->getSelectedLayer();
            layer->addElement(write, std::move(s));
            layer->addElement(write, std::move(r));
            layer->addElement(write, std::move(t));
        });
        page->firePageChanged();
        pump();
        control->getUndoRedoHandler()->clearContents();
    }

    void change(Action a, GVariant* state) {
        ActionRef ref = control->getActionDatabase()->getAction(a);
        g_action_change_state(G_ACTION(ref.get()), state);
        pump();
    }
    void activate(Action a) {
        control->getActionDatabase()->fireActivateAction(a);
        pump();
    }
    std::string stateOf(Action a) {
        ActionRef ref = control->getActionDatabase()->getAction(a);
        std::string out = control->getActionDatabase()->isActionEnabled(a) ? "" : "off:";
        if (GVariant* v = g_action_get_state(G_ACTION(ref.get()))) {
            gchar* s = g_variant_print(v, false);
            for (const char* c = s; *c; ++c) {
                if (*c != '\'' && *c != '"') {
                    out += *c;
                }
            }
            g_free(s);
            g_variant_unref(v);
        }
        return out;
    }

    void select(const std::vector<const Element*>& wanted) {
        choose(TOOL_SELECT_RECT);
        InsertionOrderRef refs;
        for (const Element* e: wanted) {
            refs.emplace_back(e, page->getSelectedLayer()->indexOf(e));
        }
        std::sort(refs.begin(), refs.end());
        auto selection = SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, std::move(refs));
        xournal->setSelection(selection.release());
        pump();
    }

    void editText() {
        choose(TOOL_TEXT);
        view->startText(text->getOrigin().x + 5, text->getOrigin().y + 5);
        pump();
        ASSERT_NE(control->getTextEditor(), nullptr);
    }

    /// The elements of the page. While a selection is open, they are on the layer all the same
    Values elements() {
        Values v;
        std::shared_lock lock(*control->getDocument());
        int strokes = 0, shapes = 0, texts = 0;
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            if (const auto* s = dynamic_cast<const Stroke*>(e)) {
                const std::string k = "s" + std::to_string(++strokes);
                v[k + ".col"] = hex(s->getColor());
                v[k + ".w"] = num(s->getWidth());
                v[k + ".fill"] = std::to_string(s->getFill());
                v[k + ".line"] = StrokeStyle::formatStyle(s->getLineStyle());
            } else if (const auto* r = dynamic_cast<const Shape*>(e)) {
                const std::string k = "r" + std::to_string(++shapes);
                const ShapeStyle& style = r->getStyle();
                v[k + ".col"] = hex(r->getColor());
                v[k + ".w"] = num(style.width);
                v[k + ".fill"] = style.fill ? hex(*style.fill) : "none";
                v[k + ".line"] = StrokeStyle::formatStyle(style.lineStyle);
                v[k + ".op"] = num(style.opacity);
            } else if (const auto* t = dynamic_cast<const Text*>(e)) {
                const std::string k = "t" + std::to_string(++texts);
                v[k + ".col"] = hex(t->getColor());
                v[k + ".font"] = t->getFont().asString();
                v[k + ".align"] = std::to_string(static_cast<int>(static_cast<TextAlignment::Value>(t->getAlign())));
                v[k + ".just"] = std::to_string(t->getJustify());
                v[k + ".text"] = t->getText();
            }
        }
        return v;
    }

    /// The tools, the settings and the action states which go with them
    Values tools() {
        ToolHandler* h = control->getToolHandler();
        Values v;
        v["tool"] = std::to_string(h->getToolType());
        for (const auto& [name, type]: {std::pair{"pen", TOOL_PEN},
                                        {"hl", TOOL_HIGHLIGHTER},
                                        {"er", TOOL_ERASER},
                                        {"txt", TOOL_TEXT},
                                        {"shape", TOOL_SHAPE}}) {
            const Tool& t = h->getTool(type);
            const std::string k = name;
            v[k + ".col"] = hex(t.getColor());
            if (t.hasCapability(TOOL_CAP_SIZE)) {
                v[k + ".size"] = std::to_string(t.getSize());
            }
            v[k + ".fill"] = std::to_string(t.getFill()) + ":" + std::to_string(t.getFillAlpha());
        }
        v["pen.line"] = StrokeStyle::formatStyle(h->getTool(TOOL_PEN).getLineStyle());
        v["er.type"] = std::to_string(h->getTool(TOOL_ERASER).getEraserType());
        v["shape.style"] = StrokeStyle::formatStyle(h->toolbarShapeStyle().lineStyle) + ":" +
                           num(h->toolbarShapeStyle().width) + ":" + num(h->toolbarShapeStyle().opacity) + ":" +
                           (h->toolbarShapeStyle().fill ? hex(*h->toolbarShapeStyle().fill) : "none");
        v["font"] = control->getSettings()->getFont().asString();
        v["a.color"] = stateOf(Action::TOOL_COLOR);
        v["a.size"] = stateOf(Action::TOOL_SIZE);
        v["a.fill"] = stateOf(Action::TOOL_FILL);
        v["a.line"] = stateOf(Action::TOOL_PEN_LINE_STYLE);
        v["a.eraser"] = stateOf(Action::TOOL_ERASER_TYPE);
        v["a.psize"] = stateOf(Action::TOOL_PEN_SIZE);
        v["a.esize"] = stateOf(Action::TOOL_ERASER_SIZE);
        v["a.hsize"] = stateOf(Action::TOOL_HIGHLIGHTER_SIZE);
        v["a.pfill"] = stateOf(Action::TOOL_PEN_FILL);
        v["a.hfill"] = stateOf(Action::TOOL_HIGHLIGHTER_FILL);
        v["a.font"] = stateOf(Action::FONT);
        v["a.bold"] = stateOf(Action::TEXT_BOLD);
        v["a.align"] = stateOf(Action::TEXT_ALIGNMENT);
        return v;
    }

    /// The undo steps, newest first. Undoes and redoes them all
    std::string history(const Values& before, const Values& after) {
        std::string steps;
        int count = 0;
        UndoRedoHandler* undo = control->getUndoRedoHandler();
        while (undo->canUndo()) {
            steps += (count++ ? "; " : "") + undo->undoDescription();
            UndoRedoController::undo(control.get());
            pump();
        }
        control->clearSelectionEndText();
        pump();
        std::string out = " | " + std::to_string(count) + (count ? " undo [" + steps + "]" : " undo");
        if (const std::string d = diff(before, elements()); !d.empty()) {
            out += " | undone differs:" + d;
        }
        while (undo->canRedo()) {
            UndoRedoController::redo(control.get());
            pump();
        }
        control->clearSelectionEndText();
        pump();
        if (const std::string d = diff(after, elements()); !d.empty()) {
            out += " | redone differs:" + d;
        }
        return out;
    }

    void gesture(const std::vector<std::pair<double, double>>& points) {
        view->onButtonPressEvent(pos(points.front().first, points.front().second));
        for (const auto& [x, y]: points) {
            view->onMotionNotifyEvent(pos(x, y));
        }
        view->onButtonReleaseEvent(pos(points.back().first, points.back().second));
        pump();
    }

    Stroke* stroke = nullptr;
    Shape* shape = nullptr;
    Text* text = nullptr;
};

struct Named {
    const char* name;
    std::function<void()> run;
};

}  // namespace

TEST_F(StyleTableGtk, eachStyleCommandOnEachContext) {
    const auto barred = [this](std::function<void(StyleEdit&)> set) {
        return [this, set] {
            StyleEdit e;
            set(e);
            control->getStyleBarController()->apply(e);
            pump();
        };
    };
    const auto size = [this](ToolSize s) {
        return [this, s] { change(Action::TOOL_SIZE, g_variant_new_uint64(static_cast<guint64>(s))); };
    };
    const std::vector<Named> commands = {
            {"color", [this] { change(Action::TOOL_COLOR, g_variant_new_uint32(0xff00aa11U)); }},
            {"size very fine", size(TOOL_SIZE_VERY_FINE)},
            {"size fine", size(TOOL_SIZE_FINE)},
            {"size medium", size(TOOL_SIZE_MEDIUM)},
            {"size thick", size(TOOL_SIZE_THICK)},
            {"size very thick", size(TOOL_SIZE_VERY_THICK)},
            {"fill on", [this] { change(Action::TOOL_FILL, g_variant_new_boolean(true)); }},
            {"fill on and off",
             [this] {
                 change(Action::TOOL_FILL, g_variant_new_boolean(true));
                 change(Action::TOOL_FILL, g_variant_new_boolean(false));
             }},
            {"line style", [this] { change(Action::TOOL_PEN_LINE_STYLE, g_variant_new_string("dash")); }},
            {"font", [this] { change(Action::FONT, g_variant_new_string("Serif 21")); }},
            {"eraser stroke",
             [this] {
                 change(Action::TOOL_ERASER_TYPE,
                        g_variant_new_uint64(static_cast<guint64>(ERASER_TYPE_DELETE_STROKE)));
             }},
            {"eraser whiteout",
             [this] {
                 change(Action::TOOL_ERASER_TYPE, g_variant_new_uint64(static_cast<guint64>(ERASER_TYPE_WHITEOUT)));
             }},
            {"pen size action",
             [this] {
                 change(Action::TOOL_PEN_SIZE, g_variant_new_uint64(static_cast<guint64>(TOOL_SIZE_VERY_THICK)));
             }},
            {"eraser size action",
             [this] {
                 change(Action::TOOL_ERASER_SIZE, g_variant_new_uint64(static_cast<guint64>(TOOL_SIZE_VERY_THICK)));
             }},
            {"highlighter size action",
             [this] {
                 change(Action::TOOL_HIGHLIGHTER_SIZE, g_variant_new_uint64(static_cast<guint64>(TOOL_SIZE_FINE)));
             }},
            {"text bold", [this] { change(Action::TEXT_BOLD, g_variant_new_boolean(true)); }},
            {"text alignment", [this] { change(Action::TEXT_ALIGNMENT, g_variant_new_uint64(1)); }},
            {"text justify", [this] { change(Action::TEXT_JUSTIFY, g_variant_new_boolean(true)); }},
            {"bar color", barred([](StyleEdit& e) { e.color = Color(0xff3344ffU); })},
            {"bar text color", barred([](StyleEdit& e) { e.textColor = Color(0xff3344ffU); })},
            {"bar width", barred([](StyleEdit& e) { e.width = 5.67; })},
            {"bar line style", barred([](StyleEdit& e) { e.lineStyle = StrokeStyle::parseStyle("dot"); })},
            {"bar opacity", barred([](StyleEdit& e) { e.opacity = 0.5; })},
            {"bar fill opacity", barred([](StyleEdit& e) { e.fillAlpha = 0x40; })},
            {"bar stroke fill", barred([](StyleEdit& e) { e.strokeFill = true; })},
            {"bar stroke fill opacity", barred([](StyleEdit& e) { e.strokeFillAlpha = 0x40; })},
            {"bar eraser type", barred([](StyleEdit& e) { e.eraserType = ERASER_TYPE_DELETE_STROKE; })},
            {"bar font size", barred([](StyleEdit& e) { e.fontSize = 19; })},
    };
    const std::vector<Named> contexts = {
            {"nothing", [this] { choose(TOOL_PEN); }},
            {"stroke", [this] { select({stroke}); }},
            {"shape", [this] { select({shape}); }},
            {"text", [this] { select({text}); }},
            {"mixed", [this] { select({stroke, shape, text}); }},
            {"typing", [this] { editText(); }},
    };

    std::vector<std::pair<std::string, std::string>> got;
    for (const Named& context: contexts) {
        for (const Named& command: commands) {
            SCOPED_TRACE(std::string(command.name) + " / " + context.name);
            begin();
            context.run();
            const Values elementsBefore = elements();
            const Values toolsBefore = tools();
            command.run();
            std::string cell = "tools:" + diff(toolsBefore, tools());
            cell += control->getTextEditor() ? " | typing" : "";
            cell += std::string(xournal->getSelection() ? " | selected" : "");
            control->clearSelectionEndText();
            pump();
            const Values elementsAfter = elements();
            cell += " | elements:" + diff(elementsBefore, elementsAfter);
            cell += history(elementsBefore, elementsAfter);
            got.emplace_back(std::string(command.name) + " / " + context.name, cell);
        }
    }
    const std::vector<Cell> table = {
#include "StyleTable.inc"
    };
    check(got, table);
}

TEST_F(StyleTableGtk, eachChangeOfTheToolInEachContext) {
    const auto pick = [this](ToolType type) {
        return [this, type] { change(Action::SELECT_TOOL, g_variant_new_uint64(static_cast<guint64>(type))); };
    };
    const std::vector<Named> changes = {
            {"to pen", pick(TOOL_PEN)},
            {"to highlighter", pick(TOOL_HIGHLIGHTER)},
            {"to eraser", pick(TOOL_ERASER)},
            {"to hand", pick(TOOL_HAND)},
            {"to select rect", pick(TOOL_SELECT_RECT)},
            {"to text", pick(TOOL_TEXT)},
            {"to smart select", pick(TOOL_SMART_SELECT)},
            {"to rectangle", [this] { change(Action::TOOL_DRAW_RECTANGLE, g_variant_new_boolean(true)); }},
            {"to spline mode", [this] { change(Action::TOOL_DRAW_SPLINE, g_variant_new_boolean(true)); }},
            {"to recognizer mode", [this] { change(Action::TOOL_DRAW_SHAPE_RECOGNIZER, g_variant_new_boolean(true)); }},
            {"to default tool", [this] { activate(Action::SELECT_DEFAULT_TOOL); }},
            {"by line style", [this] { change(Action::TOOL_PEN_LINE_STYLE, g_variant_new_string("dot")); }},
            {"by eraser type",
             [this] {
                 change(Action::TOOL_ERASER_TYPE, g_variant_new_uint64(static_cast<guint64>(ERASER_TYPE_WHITEOUT)));
             }},
    };
    const std::vector<Named> contexts = {
            {"stroke selected", [this] { select({stroke}); }},
            {"text selected", [this] { select({text}); }},
            {"typing", [this] { editText(); }},
            {"new text",
             [this] {
                 choose(TOOL_TEXT);
                 view->startText(100, 500);
                 pump();
             }},
            {"pen gesture",
             [this] {
                 choose(TOOL_PEN);
                 view->onButtonPressEvent(pos(100, 600));
                 view->onMotionNotifyEvent(pos(150, 620));
                 view->onMotionNotifyEvent(pos(200, 600));
                 pump();
             }},
            {"spline",
             [this] {
                 choose(TOOL_PEN);
                 change(Action::TOOL_DRAW_SPLINE, g_variant_new_boolean(true));
                 gesture({{100, 600}});
                 gesture({{200, 620}});
             }},
            {"set square",
             [this] {
                 choose(TOOL_PEN);
                 change(Action::SETSQUARE, g_variant_new_boolean(true));
             }},
    };

    std::vector<std::pair<std::string, std::string>> got;
    for (const Named& context: contexts) {
        for (const Named& change_: changes) {
            SCOPED_TRACE(std::string(change_.name) + " / " + context.name);
            begin();
            context.run();
            const auto state = [this] {
                Values v = tools();
                v["selected"] = xournal->getSelection() ?
                                        std::to_string(xournal->getSelection()->getElementsView().size()) :
                                        "no";
                v["typing"] = control->getTextEditor() ? "yes" : "no";
                v["a.setsquare"] = stateOf(Action::SETSQUARE);
                v["a.tool"] = stateOf(Action::SELECT_TOOL);
                v["a.spline"] = stateOf(Action::TOOL_DRAW_SPLINE);
                v["a.recog"] = stateOf(Action::TOOL_DRAW_SHAPE_RECOGNIZER);
                v["a.rect"] = stateOf(Action::TOOL_DRAW_RECTANGLE);
                v["a.textalign"] = stateOf(Action::TEXT_ALIGNMENT);
                v["a.italic"] = stateOf(Action::TEXT_ITALIC);
                v["a.highlight"] = stateOf(Action::TEXT_HIGHLIGHT);
                v["elements"] = std::to_string(elementCount());
                v["undo"] = std::to_string(control->getUndoRedoHandler()->canUndo());
                return v;
            };
            const Values before = state();
            change_.run();
            if (std::string(context.name) == "pen gesture") {
                // Does the stroke still land on the page?
                view->onButtonReleaseEvent(pos(200, 600));
                pump();
            }
            got.emplace_back(std::string(change_.name) + " / " + context.name, diff(before, state()));
        }
    }
    const std::vector<Cell> table = {
#include "ToolChangeTable.inc"
    };
    check(got, table);
}
