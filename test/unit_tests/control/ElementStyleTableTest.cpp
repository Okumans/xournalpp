/*
 * Xournal++
 *
 * What each command on a selection does to each kind of element and to mixtures of them, and what the style bar shows
 * for them, as tables. A cell holds what differs afterwards, the name of the undo step, and what undo and redo leave
 * different (nothing).
 *
 * XOJ_PRINT_TABLE=1 prints the cells as they come out, to be pasted into the .inc files after an intended change.
 *
 * @license GNU GPLv2 or later
 */

#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "control/SearchControl.h"
#include "control/stylebar/SelectionStyleProvider.h"
#include "control/stylebar/StyleBarModel.h"
#include "control/tools/EditSelectionContents.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/StrokeStyle.h"
#include "model/XojPage.h"
#include "undo/ElementSteps.h"
#include "undo/UndoAction.h"

#include "DocumentEdit.h"
#include "KindElements.h"

using namespace xoj::stylebar;
using namespace xoj::test;

namespace {

struct Cell {
    const char* row;
    const char* column;
    const char* expected;
};

using Cells = std::vector<std::pair<std::string, std::string>>;

void check(const Cells& got, const std::vector<Cell>& table) {
    std::map<std::string, std::string> expected;
    for (const Cell& c: table) {
        expected[std::string(c.row) + " / " + c.column] = c.expected;
    }
    if (std::getenv("XOJ_PRINT_TABLE")) {
        for (const auto& [name, value]: got) {
            const auto slash = name.find(" / ");
            std::cout << "CELL    {\"" << name.substr(0, slash) << "\", \"" << name.substr(slash + 3)
                      << "\",\nCELL     \"" << value << "\"},\n";
        }
    }
    EXPECT_EQ(got.size(), expected.size());
    for (const auto& [name, value]: got) {
        EXPECT_EQ(value, expected[name]) << name;
    }
}

using Names = std::vector<std::string>;

std::string columnOf(const Names& names) {
    std::string out;
    for (const auto& n: names) {
        out += (out.empty() ? "" : "+") + n;
    }
    return out;
}

/// These elements on a page, selected
struct Selected {
    explicit Selected(const Names& names): names(names) {
        doc.addPage(writeTo(doc), page);
        Layer* layer = page->getSelectedLayer();
        std::vector<SelectedElement> all;
        for (const auto& name: names) {
            auto e = makeElement(name);
            elements.push_back(e.get());
            all.push_back({e.get(), static_cast<Element::Index>(all.size())});
            layer->addElement(writeTo(doc), std::move(e));
        }
        contents = std::make_unique<EditSelectionContents>(xoj::util::Rectangle<double>{0, 0, 200, 200},
                                                           xoj::util::Rectangle<double>{0, 0, 200, 200}, page, layer,
                                                           nullptr);
        contents->setElements(all);
    }

    Values values() const {
        Values v;
        for (size_t i = 0; i < names.size(); ++i) {
            describe(*elements[i], names[i], v);
        }
        return v;
    }

    Names names;
    DocumentHandler handler;
    Document doc{&handler};
    PageRef page = std::make_shared<XojPage>(500, 500);
    std::vector<const Element*> elements;
    std::unique_ptr<EditSelectionContents> contents;
};

const std::vector<Names> SELECTIONS = {
        {"pen"},           {"filled"},
        {"marker"},        {"whiteout"},
        {"box"},           {"labelled"},
        {"arrow"},         {"text"},
        {"formula"},       {"link"},
        {"image"},         {"pen", "whiteout"},
        {"text", "plain"}, {"filled", "marker", "whiteout", "labelled", "arrow", "text", "formula", "link", "image"}};

using Command = std::function<UndoActionPtr(EditSelectionContents&)>;

struct NamedCommand {
    const char* name;
    Command run;
};

Command bar(std::function<void(StyleEdit&)> set, StyleApplyContext ctx = {}) {
    return [set, ctx](EditSelectionContents& c) {
        StyleEdit edit;
        set(edit);
        return c.applyStyleEdit(edit, ctx);
    };
}

std::string cell(const Names& names, const Command& run) {
    Selected s(names);
    const Values before = s.values();
    const UndoActionPtr step = run(*s.contents);
    const Values after = s.values();
    std::string out = "elements:" + diff(before, after) + " | " + (step ? "[" + step->getText() + "]" : "no step");
    if (step) {
        EXPECT_TRUE(step->undo(s.doc, nullptr));
        if (const std::string d = diff(before, s.values()); !d.empty()) {
            out += " | undone differs:" + d;
        }
        EXPECT_TRUE(step->redo(s.doc, nullptr));
        if (const std::string d = diff(after, s.values()); !d.empty()) {
            out += " | redone differs:" + d;
        }
    }
    return out;
}

StyleApplyContext toolSizes() {
    StyleApplyContext ctx;
    ctx.widths = {.pen = 5, .highlighter = 6, .shape = 7};
    return ctx;
}

StyleApplyContext fillAlphas() {
    StyleApplyContext ctx;
    ctx.penFillAlpha = 11;
    ctx.highlighterFillAlpha = 22;
    return ctx;
}

template <class T>
std::string shown(const Mixed<T>& value, std::function<std::string(const T&)> text) {
    return value ? text(*value) : "mixed";
}
std::string shownColor(const std::optional<Color>& c) { return c ? hex(*c) : "none"; }
std::string yesNo(const bool& b) { return b ? "yes" : "no"; }

/// The controls which the bar shows, with their values
std::string describeBar(const StyleBarState& s) {
    std::string out;
    const auto num_ = [](const double& d) { return num(d); };
    const auto add = [&out](const std::string& key, const std::string& value) { out += " " + key + "=" + value; };
    for (const StyleGroup g: s.groups) {
        switch (g) {
            case StyleGroup::Stroke:
                add(s.colorOnlyLabel ? "color" : "stroke", shown<Color>(s.color, hex));
                break;
            case StyleGroup::Fill:
                if (s.fillMode == FillMode::ShapeColor) {
                    add("fill", shown<std::optional<Color>>(s.fill, shownColor));
                } else {
                    add("filled", shown<bool>(s.strokeFilled, yesNo) + ":" +
                                          (s.strokeFillAlpha ? std::to_string(*s.strokeFillAlpha) : "-"));
                }
                break;
            case StyleGroup::Width:
                add("width", shown<double>(s.width, num_) + ":" +
                                     (s.widthTable ? "table" + num((*s.widthTable)[0]) : "no table") + ":" +
                                     (s.toolSize ? std::to_string(*s.toolSize) : "-"));
                break;
            case StyleGroup::LineStyle:
                add("line", shown<LineStyle>(s.lineStyle, StrokeStyle::formatStyle));
                break;
            case StyleGroup::Corners:
                add("corners", shown<ShapeCorners>(s.corners, [](const auto& c) { return std::string(toString(c)); }));
                break;
            case StyleGroup::Path:
                add("path", shown<PathMode>(s.pathMode, [](const auto& c) { return std::string(toString(c)); }));
                break;
            case StyleGroup::Heads:
                add("heads",
                    shown<ArrowHead>(s.startHead, [](const auto& c) { return std::string(toString(c)); }) + "," +
                            shown<ArrowHead>(s.endHead, [](const auto& c) { return std::string(toString(c)); }));
                break;
            case StyleGroup::Font:
                add("font",
                    (s.showFontFamily ? shown<std::string>(s.fontFamily, [](const auto& f) { return f; }) + "," :
                                        std::string()) +
                            shown<double>(s.fontSize, num_));
                break;
            case StyleGroup::TextStyle:
                add("words", "b:" + shown<bool>(s.textBold, yesNo) + ",i:" + shown<bool>(s.textItalic, yesNo) +
                                     ",u:" + shown<bool>(s.textUnderline, yesNo) +
                                     ",s:" + shown<bool>(s.textStrikethrough, yesNo) +
                                     ",sup:" + shown<bool>(s.textSuperscript, yesNo) +
                                     ",sub:" + shown<bool>(s.textSubscript, yesNo));
                break;
            case StyleGroup::TextColor:
                add("textcolor",
                    shown<Color>(s.textColor, hex) +
                            (s.showTextHighlight ? "," + shown<std::optional<Color>>(s.textHighlight, shownColor) :
                                                   std::string()));
                break;
            case StyleGroup::TextAlign:
                add("align",
                    (s.showTextAlign ? shown<TextAlignment::Value>(
                                               s.textAlignment, [](const auto& a) { return std::to_string(int(a)); }) :
                                       std::string("hidden")) +
                            (s.showTextJustify ? "," + shown<bool>(s.textJustify, yesNo) : std::string()));
                break;
            case StyleGroup::Opacity:
                add("opacity", shown<double>(s.opacity, num_));
                break;
            case StyleGroup::Link:
                add("link", s.link ? (*s.link ? "yes" : "no") : "mixed");
                break;
            case StyleGroup::Order:
                break;  // always there
            default:
                add("unexpected", std::to_string(static_cast<int>(g)));
        }
    }
    return out;
}

}  // namespace

TEST(ElementStyleTable, eachCommandOnEachSelection) {
    const Color blue(0xff3344ffU);
    const std::vector<NamedCommand> commands = {
            {"color", [=](auto& c) { return c.setColor(blue); }},
            {"size", [](auto& c) { return c.setSize(3, 4, 5, 6); }},
            {"fill", [](auto& c) { return c.setFill(50, 60, 70); }},
            {"no fill", [](auto& c) { return c.setFill(-1, -1, -1); }},
            {"line style", [](auto& c) { return c.setLineStyle(StrokeStyle::parseStyle("dot")); }},
            {"font", [](auto& c) { return c.setFont(XojFont("Serif", 21)); }},
            {"align", [](auto& c) { return c.setTextAlignment(TextAlignment::RIGHT); }},
            {"justify", [](auto& c) { return c.setTextJustify(true); }},
            {"bold", [](auto& c) { return c.setTextBold(true); }},
            {"italic", [](auto& c) { return c.setTextItalic(true); }},
            {"underline", [](auto& c) { return c.setTextInlineAttribute(Text::UNDERLINE, true); }},
            {"superscript", [](auto& c) { return c.setTextInlineAttribute(Text::SUPERSCRIPT, true); }},
            {"family", [](auto& c) { return c.setTextFontFamily("Serif"); }},
            {"font size", [](auto& c) { return c.setTextFontSize(20); }},
            {"bar color", bar([=](StyleEdit& e) { e.color = blue; })},
            {"bar fill", bar([=](StyleEdit& e) { e.fill = blue; })},
            {"bar no fill", bar([=](StyleEdit& e) { e.fill = std::optional<Color>(); })},
            {"bar fill opacity", bar([=](StyleEdit& e) { e.fillAlpha = 0x40; })},
            {"bar stroke fill", bar([=](StyleEdit& e) { e.strokeFill = true; }, fillAlphas())},
            {"bar no stroke fill", bar([=](StyleEdit& e) { e.strokeFill = false; }, fillAlphas())},
            {"bar stroke fill opacity", bar([=](StyleEdit& e) { e.strokeFillAlpha = 33; }, fillAlphas())},
            {"bar stroke fill with opacity", bar(
                                                     [=](StyleEdit& e) {
                                                         e.strokeFill = true;
                                                         e.strokeFillAlpha = 33;
                                                     },
                                                     fillAlphas())},
            {"bar width", bar([=](StyleEdit& e) { e.width = 5.67; })},
            {"bar tool size", bar([=](StyleEdit& e) { e.toolSize = TOOL_SIZE_THICK; }, toolSizes())},
            {"bar line style", bar([=](StyleEdit& e) { e.lineStyle = StrokeStyle::parseStyle("dot"); })},
            {"bar corners", bar([=](StyleEdit& e) { e.corners = ShapeCorners::Sharp; })},
            {"bar path", bar([=](StyleEdit& e) { e.pathMode = PathMode::Sharp; })},
            {"bar heads", bar([=](StyleEdit& e) {
                 e.startHead = ArrowHead::Dot;
                 e.endHead = ArrowHead::Bar;
             })},
            {"bar opacity", bar([=](StyleEdit& e) { e.opacity = 0.5; })},
            {"bar font", bar([=](StyleEdit& e) { e.font = XojFont("Serif", 21); })},
            {"bar font size", bar([=](StyleEdit& e) { e.fontSize = 40; })},
            {"bar larger font", bar([=](StyleEdit& e) { e.fontSizeDelta = 2; })},
            {"bar text color", bar([=](StyleEdit& e) { e.textColor = blue; })},
            {"bar highlight", bar([=](StyleEdit& e) { e.textHighlight = blue; })},
            {"bar no highlight", bar([=](StyleEdit& e) { e.textHighlight = std::optional<Color>(); })},
            {"bar align", bar([=](StyleEdit& e) { e.textAlignment = TextAlignment::LEFT; })},
    };
    Cells got;
    for (const auto& command: commands) {
        for (const auto& names: SELECTIONS) {
            SCOPED_TRACE(std::string(command.name) + " / " + columnOf(names));
            got.emplace_back(std::string(command.name) + " / " + columnOf(names), cell(names, command.run));
        }
    }
    check(got, {
#include "ElementStyleTable.inc"
               });
}

/// The same value again, for the elements which have it
TEST(ElementStyleTable, theSameValueAgain) {
    const std::vector<std::pair<NamedCommand, Names>> commands = {
            {{"color", [](auto& c) { return c.setColor(Color(0xff101010U)); }}, {"pen", "line"}},
            {{"color", [](auto& c) { return c.setColor(Color(0xff303030U)); }}, {"box"}},
            {{"size", [](auto& c) { return c.setSize(1.41, 8.5, 10, 1.41); }}, {"pen", "marker", "whiteout", "box"}},
            {{"size", [](auto& c) { return c.setSize(1.41, 8.5, 10, 3); }}, {"pen", "box"}},
            {{"fill", [](auto& c) { return c.setFill(200, 200, 200); }}, {"filled"}},
            {{"line style", [](auto& c) { return c.setLineStyle(LineStyle()); }}, {"pen", "box"}},
            {{"font", [](auto& c) { return c.setFont(XojFont("Sans", 15)); }}, {"line"}},
            {{"bold", [](auto& c) { return c.setTextBold(false); }}, {"line"}},
            {{"bar color", bar([](StyleEdit& e) { e.color = Color(0xff101010U); })}, {"pen", "line"}},
            {{"bar width", bar([](StyleEdit& e) { e.width = 1.41; })}, {"pen", "box"}},
    };
    Cells got;
    for (const auto& [command, names]: commands) {
        got.emplace_back(std::string(command.name) + " / " + columnOf(names), cell(names, command.run));
    }
    check(got, {
#include "ElementStyleSameValueTable.inc"
               });
}

TEST(ElementStyleTable, whatTheStyleBarShows) {
    SelectionWidthTables tables;
    tables.pen = {0.42, 0.85, 1.41, 2.26, 5.67};
    tables.highlighter = {2.83, 5.67, 8.5, 14.17, 19.84};
    tables.shape = {0.85, 1.41, 2.26, 4.0, 6.0};
    auto selections = SELECTIONS;
    for (const Names& more: std::vector<Names>{{"pen", "plain"},
                                               {"pen", "filled"},
                                               {"pen", "marker"},
                                               {"marker", "whiteout"},
                                               {"pen", "marker", "whiteout"},
                                               {"box", "labelled"},
                                               {"labelled", "arrow"},
                                               {"box", "arrow"},
                                               {"box", "pen"},
                                               {"box", "marker"},
                                               {"box", "whiteout"},
                                               {"box", "pen", "marker"},
                                               {"box", "pen", "whiteout"},
                                               {"text", "line"},
                                               {"text", "labelled"},
                                               {"text", "whiteout"},
                                               {"formula", "text"},
                                               {"formula", "pen"},
                                               {"formula", "box", "pen"},
                                               {"image", "pen"},
                                               {"link", "text"}}) {
        selections.push_back(more);
    }
    Cells got;
    for (const auto& names: selections) {
        const Selected s(names);
        got.emplace_back("bar / " + columnOf(names), describeBar(makeSelectionState(s.elements, tables)));
    }
    check(got, {
#include "ElementStyleBarTable.inc"
               });
}

TEST(ElementStyleTable, namesInTheUndoMenu) {
    Cells got;
    for (const Names& names: std::vector<Names>{{"pen"},
                                                {"marker"},
                                                {"whiteout"},
                                                {"box"},
                                                {"arrow"},
                                                {"text"},
                                                {"formula"},
                                                {"link"},
                                                {"image"},
                                                {"pen", "marker"},
                                                {"text", "line"},
                                                {"pen", "box"},
                                                {"image", "formula", "text"}}) {
        const Selected s(names);
        got.emplace_back("steps / " + columnOf(names), xoj::undo::insertText(*s.elements.front()) + ", " +
                                                               xoj::undo::pasteText(s.elements) + ", " +
                                                               xoj::undo::deleteText(s.elements));
    }
    got.emplace_back("steps / nothing", xoj::undo::pasteText({}) + ", " + xoj::undo::deleteText({}));
    check(got, {
#include "ElementStepNamesTable.inc"
               });
}

TEST(ElementStyleTable, whatTheSearchFinds) {
    Cells got;
    for (const Names& names: SELECTIONS) {
        const Selected s(names);
        std::string out;
        for (const char* needle: {"words", "goes", "link", "x"}) {
            SearchControl search(s.page, nullptr);
            size_t occurrences = 0;
            search.search(needle, 1, &occurrences, nullptr);
            out += std::string(" ") + needle + ":" + std::to_string(occurrences);
        }
        got.emplace_back("search / " + columnOf(names), out);
    }
    check(got, {
#include "ElementSearchTable.inc"
               });
}
