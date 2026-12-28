/*
 * Xournal++
 *
 * Smart Select, the tools for PDF text and the Text tool, followed from the events of the devices to what is selected,
 * marked or edited in the end, as SelectGesturesGtkTest.cpp does for box, lasso and select object. After every case the
 * pen must draw again.
 *
 * The table was recorded when the page view did all this itself. The page:
 *   PDF text      "alpha beta gamma" (y = 100), "delta epsilon" (130), "covered words" (200), a link to page 2 (600)
 *   strokes       "s" over "covered words", "p" (y = 300), "k" over the link
 *   other things  "t" the text "one two three", "r" a box with the label "box label", "f" a formula, "l" an old link
 *
 * @license GNU GPLv2 or later
 */

#include <array>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <cairo-pdf.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../LatexControllerTestPeer.h"
#include "../PageViewTestPeer.h"
#include "../TextEditorTestPeer.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "model/DocumentWrite.h"
#include "model/Font.h"
#include "model/Link.h"
#include "model/LinkTarget.h"
#include "model/PageType.h"
#include "model/Shape.h"
#include "model/Text.h"
#include "undo/UndoRedoHandler.h"
#include "util/Color.h"

#include "GestureTableFixture.h"

namespace {

using xoj::test::P;

constexpr std::array<ToolType, 4> TOOLS{TOOL_SMART_SELECT, TOOL_SELECT_PDF_TEXT_LINEAR, TOOL_SELECT_PDF_TEXT_RECT,
                                        TOOL_TEXT};

constexpr P T1{64, 95};          ///< on the first word of the first line
constexpr P T1_END{520, 95};     ///< behind the first line
constexpr P T2_END{520, 125};    ///< behind the second line
constexpr P S{64, 195};          ///< on the stroke over PDF text
constexpr P PLAIN{64, 300};      ///< on the stroke beside PDF text
constexpr P TEXT{305, 312};      ///< on the first word of the text element
constexpr P TEXT_END{430, 312};  ///< behind its last word
constexpr P LABEL{375, 440};     ///< in the middle of the box, on its label
constexpr P LINK{110, 594};      ///< on the link of the PDF, below its stroke
constexpr P NOTHING{250, 700};   ///< on no element and no text

class TextGesturesGtk: public xoj::test::GestureTableFixture {
protected:
    TextGesturesGtk() {
        drawPdf = [](cairo_t* cr) {
            const std::vector<std::pair<double, const char*>> lines{
                    {100, "alpha beta gamma"}, {130, "delta epsilon"}, {200, "covered words"}};
            for (const auto& [y, line]: lines) {
                cairo_move_to(cr, 60, y);
                cairo_show_text(cr, line);
            }
            cairo_tag_begin(cr, CAIRO_TAG_LINK, "page=2 pos=[0 0]");
            cairo_move_to(cr, 60, 600);
            cairo_show_text(cr, "to the second page");
            cairo_tag_end(cr, CAIRO_TAG_LINK);
            cairo_show_page(cr);
            cairo_move_to(cr, 60, 100);
            cairo_show_text(cr, "second page");
        };
    }

    Element* add(const std::string& name, ElementPtr element) {
        Element* e = element.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(element)); });
        named[e] = name;
        return e;
    }

    void addElements() override {
        named[addStroke(195)] = "s";
        named[addStroke(300)] = "p";
        auto text = std::make_unique<Text>();
        text->setText("one two three");
        text->setFont(XojFont("Sans", 16));
        text->move(300, 300);
        add("t", std::move(text));
        auto label = std::make_unique<Text>();
        label->setText("box label");
        label->setFont(XojFont("Sans", 16));
        auto box = Shape::makeClosed(ShapeKind::Rectangle, {{375, 440}, 150, 80, 0}, Colors::red, {});
        box->setLabel(std::move(label));
        add("r", std::move(box));
        auto link = std::make_unique<Link>();
        link->setText("an old link");
        link->setFont(XojFont("Sans", 16));
        link->setLink(std::make_shared<UrlTarget>("https://example.invalid/"));
        link->move(300, 640);
        add("l", std::move(link));
        LatexControllerTestPeer::insert(control.get(), page, 300, 520);
        named[*page->getSelectedLayer()->getElementsView().rbegin()] = "f";
        control->clearSelection();
        page->firePageChanged();
        control->getScrollHandler()->scrollToPage(0);
        pump();
    }

    void reset() override {
        tellsPage = true;
        tellsWords = true;
        window->getPdfToolbox()->cancelSelection();
        GestureTableFixture::reset();
    }

    std::string outcome() const override {
        std::string out = selected();
        auto* toolbox = window->getPdfToolbox();
        if (const auto* pdf = toolbox->getSelection(); pdf && pdf->isFinalized()) {
            std::string words = pdf->getSelectedText();
            for (char& c: words) {
                c = c == '\n' ? '/' : c;
            }
            out += " [" + (tellsWords ? words : "?") + "]";
        }
        if (!toolbox->isHidden()) {
            out += " bar";
        }
        if (const auto* editor = view->getTextEditor()) {
            auto* buffer = TextEditorTestPeer::buffer(editor);
            auto textOf = [buffer](GtkTextIter from, GtkTextIter to) {
                char* s = gtk_text_buffer_get_text(buffer, &from, &to, true);
                std::string text(s);
                g_free(s);
                return text;
            };
            GtkTextIter start, end, from, to;
            gtk_text_buffer_get_bounds(buffer, &start, &end);
            gtk_text_buffer_get_selection_bounds(buffer, &from, &to);
            out += " |" + textOf(start, from);
            out += gtk_text_iter_equal(&from, &to) ? "" : "<" + textOf(from, to) + ">";
            out += textOf(to, end) + "|";
        }
        if (const std::string opens = PageViewTestPeer::opensOnRelease(view); !opens.empty()) {
            out += " opens " + opens;
        }
        if (tellsPage && control->getCurrentPageNo() != 0) {
            out += " page:" + std::to_string(control->getCurrentPageNo());
        }
        return out;
    }

    void doublePress(P at) {
        click(at);
        press(at);
        send(BUTTON_2_PRESS_EVENT, at, 1);
        last = at;
    }
    void triplePress(P at) {
        doublePress(at);
        release(at);
        press(at);
        send(BUTTON_3_PRESS_EVENT, at, 1);
    }
    /// Everything of a drag but the release
    void dragTo(P from, P to) {
        press(from);
        move({(from.x + to.x) / 2, (from.y + to.y) / 2});
        move(to);
        last = to;
    }
    void drag(P from, P to) {
        dragTo(from, to);
        release(to);
    }
    /// Whether the current page is part of the outcome: it is where a link leads. While a drag leaves the page it
    /// changes at some moment, when the canvas scrolls.
    bool tellsPage = true;

    /// Whether the marked words of the PDF are part of the outcome. A double press beside all text marks the nearest
    /// word with Poppler 24.02, and none with 26.12.
    bool tellsWords = true;

    /// Nothing is opened: what a release would open is a dialog
    void giveUp() {
        note();
        xournal->cancelActiveToolInput();
        pump();
    }
};

class TextGesturesTable: public TextGesturesGtk, public ::testing::WithParamInterface<std::tuple<size_t, double>> {
protected:
    void shift() { state = GDK_SHIFT_MASK; }
    void alt() { state = GDK_ALT_MASK; }
    void ctrl() { state = GDK_CONTROL_MASK; }
    void noKeys() { state = GdkModifierType(0); }

    void twoFingers(P from, P to) {
        control->getSettings()->setTouchDrawingEnabled(true);
        deviceClass = INPUT_DEVICE_TOUCHSCREEN;
        auto* first = reinterpret_cast<GdkEventSequence*>(0x10);
        auto* second = reinterpret_cast<GdkEventSequence*>(0x20);
        finger = first;
        dragTo(from, to);
        note();
        finger = second;
        press({to.x, to.y + 100});
        note();
        finger = first;
        move({to.x + 10, to.y + 10});
        finger = second;
        release({to.x, to.y + 100});
        finger = first;
        release(to);
        control->getSettings()->setTouchDrawingEnabled(false);
    }

    void onPageWithoutPdf(const std::function<void()>& run) {
        view = xournal->getViewFor(1);
        page = view->getPage();
        edit([&](const DocumentWrite& write) { page->setBackgroundType(write, PageType(PageTypeFormat::Plain)); });
        ASSERT_EQ(page->getPdfPageNr(), npos);
        run();
        notes += outcome() + " then ";
        control->clearSelectionEndText();
        window->getPdfToolbox()->cancelSelection();
        view = xournal->getViewFor(0);
        page = view->getPage();
        control->firePageSelected(page);
    }

    /// A drag from here to there, with something in the middle
    void interrupted(P from, P to, const std::string& by) {
        tellsPage = false;
        if (by == "twoFingers") {
            twoFingers(from, to);
            return;
        }
        if (by == "button" || by == "buttonAsTip") {
            setButtons(by == "buttonAsTip", false);
        }
        dragTo(from, to);
        if (by == "anotherTool") {
            choose(TOOL_HAND);
        } else if (by == "undo") {
            control->getActionDatabase()->fireActivateAction(Action::UNDO);
        } else if (by == "escape") {
            key(GDK_KEY_Escape);
        } else if (by == "button" || by == "buttonAsTip") {
            send(BUTTON_PRESS_EVENT, last, 2);
            note();
            send(BUTTON_RELEASE_EVENT, last, 2);
        } else if (by == "anotherPage") {
            move({to.x, 1100});
        } else if (by == "leaveAndComeBack") {
            send(LEAVE_EVENT, last);
            send(ENTER_EVENT, last);
        } else if (by == "grab") {
            send(GRAB_BROKEN_EVENT, last);
        } else {
            FAIL() << by;
        }
        pump();
        note();
        goOnAndRelease();
        // The pointer moves on without a button: nothing goes on
        move({last.x - 40, last.y});
    }
};

/// Set XOPP_RECORD to print the results instead of comparing them
TEST_P(TextGesturesTable, whatIsSelectedOrEdited) {
    struct Row {
        std::string name;
        std::function<void()> run;
        /// In the order of TOOLS
        std::array<const char*, 4> expected;
    };
    const std::vector<Row> rows{
#include "TextGesturesTable.inc"
    };
    const auto [toolIndex, zoom] = GetParam();
    const bool record = std::getenv("XOPP_RECORD") != nullptr;
    open(TOOLS[toolIndex], zoom);
    for (const Row& row: rows) {
        SCOPED_TRACE(row.name);
        reset();
        row.run();
        const std::string actual = finish();
        if (record) {
            std::cout << "ROW|" << zoom << "|" << toolIndex << "|" << row.name << "|" << actual << std::endl;
        } else {
            EXPECT_EQ(actual, row.expected[toolIndex]);
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Tools, TextGesturesTable,
                         ::testing::Combine(::testing::Range(size_t{0}, TOOLS.size()), ::testing::Values(1.0, 3.0)),
                         [](const auto& info) {
                             return std::string(toolTypeToString(TOOLS[std::get<0>(info.param)])) + "AtZoom" +
                                    std::to_string(static_cast<int>(std::get<1>(info.param)));
                         });

/// Bold and underline chosen before the click which begins a new text are for what is typed then. The click, a pointer
/// which trembles during it and another click into the empty text do not leave the only place it has.
TEST_F(TextGesturesGtk, aNewTextHasTheStyleChosenBefore) {
    open(TOOL_TEXT, 1.0);
    for (const int clicks: {1, 2}) {
        SCOPED_TRACE(clicks);
        reset();
        ToolHandler* tools = control->getToolHandler();
        tools->setTextDefaultBold(true);
        tools->setTextDefaultAttribute(Text::UNDERLINE, true);
        for (int i = 0; i < clicks; i++) {
            press(NOTHING);
            move({NOTHING.x + 2, NOTHING.y + 1});
            release({NOTHING.x + 2, NOTHING.y + 1});
        }
        auto* editor = view->getTextEditor();
        ASSERT_NE(editor, nullptr);
        TextEditorTestPeer::commitString(editor, "Pre");
        control->clearSelectionEndText();
        tools->setTextDefaultBold(false);
        tools->setTextDefaultAttribute(Text::UNDERLINE, false);

        const auto* text = dynamic_cast<const Text*>(*page->getSelectedLayer()->getElementsView().rbegin());
        ASSERT_NE(text, nullptr);
        ASSERT_EQ(text->getText(), "Pre");
        ASSERT_EQ(text->getStyleRuns().size(), 1U);
        const auto& run = text->getStyleRuns().front();
        EXPECT_TRUE(Text::isBold(run.font));
        EXPECT_EQ(run.attributes, uint32_t(Text::UNDERLINE));
    }
}

/// A press while an input method is composing takes what was composed and moves the cursor
TEST_F(TextGesturesGtk, aPressWhileComposing) {
    open(TOOL_TEXT, 1.0);
    reset();
    click(TEXT);
    auto* editor = view->getTextEditor();
    ASSERT_NE(editor, nullptr);
    const auto state = GdkModifierType(GDK_CONTROL_MASK | GDK_SHIFT_MASK);
    for (guint keyval: {guint(GDK_KEY_U), guint(GDK_KEY_e), guint(GDK_KEY_9)}) {
        TextEditorTestPeer::filterKey(editor, keyval, state, true);
        TextEditorTestPeer::filterKey(editor, keyval, state, false);
    }
    if (TextEditorTestPeer::preedit(editor).empty()) {
        GTEST_SKIP() << "The input method of this machine does not compose";
    }
    drag(TEXT, TEXT_END);
    EXPECT_EQ(TextEditorTestPeer::preedit(editor), "");
    EXPECT_EQ(view->getTextEditor(), editor);
    EXPECT_EQ(PageViewTestPeer::gesture(view, control.get()), "text");
    const std::string words = outcome();
    EXPECT_NE(words.find("two three>"), std::string::npos) << words;
}

}  // namespace
