/*
 * Xournal++
 *
 * "Duplicate page" copies everything on the page, including what is selected or being typed
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../TextEditorTestPeer.h"
#include "../gui/SidebarGtkFixture.h"
#include "control/actions/ActionDatabase.h"
#include "control/pages/PageController.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "model/DocumentWrite.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/Text.h"

namespace {
using namespace xoj::sidebar_test;

class DuplicatePageGtk: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        makePages(3);
        view = control->getWindow()->getXournal()->getViewFor(0);
        ASSERT_NE(view, nullptr);
    }

    Layer* layerOf(size_t pageNo) const { return control->getDocument()->getPage(pageNo)->getSelectedLayer(); }

    Stroke* addStroke(double y) {
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(2);
        stroke->addPoint(Point(100, y));
        stroke->addPoint(Point(200, y));
        Stroke* raw = stroke.get();
        edit([&](const DocumentWrite& write) { layerOf(0)->addElement(write, std::move(stroke)); });
        return raw;
    }

    void choose(ToolType type) {
        control->getActionDatabase()->fireChangeActionState(Action::SELECT_TOOL, type);
        runMainLoop(20);
    }

    /// What the elements of a page say
    std::string contents(size_t pageNo) const {
        std::string out;
        auto text = [&](const Text* t) { out += " '" + t->getText() + "'"; };
        for (const Element* e: layerOf(pageNo)->getElementsView()) {
            if (const auto* t = dynamic_cast<const Text*>(e)) {
                text(t);
            } else if (const auto* shape = dynamic_cast<const Shape*>(e)) {
                out += " shape";
                if (shape->getLabel()) {
                    text(shape->getLabel());
                }
            } else {
                out += " stroke@" + std::to_string(std::llround(e->getBoundingBox().y));
            }
        }
        return out;
    }

    /// Duplicates the first page (and the others, if more are selected) and compares each copy with its original
    void expectCopies(std::vector<size_t> originals, const std::string& first) {
        control->getPageController().duplicatePages(control->getPageController().selectedPages());
        runMainLoop();
        const size_t copyOfFirst = originals.back() + 1;
        EXPECT_EQ(contents(0), first) << "the original";
        EXPECT_EQ(contents(copyOfFirst), first) << "the copy";
    }

    XojPageView* view = nullptr;
};

// R7-4
TEST_F(DuplicatePageGtk, theCopyHasWhatIsSelected) {
    addStroke(100);
    Stroke* b = addStroke(120);
    addStroke(140);
    const std::string all = contents(0);
    InsertionOrderRef refs;
    refs.emplace_back(b, layerOf(0)->indexOf(b));
    control->getWindow()->getXournal()->setSelection(
            SelectionFactory::createFromElementsOnActiveLayer(control.get(), control->getDocument()->getPage(0), view,
                                                              std::move(refs))
                    .release());
    expectCopies({0}, all);
}

TEST_F(DuplicatePageGtk, theCopyShowsTheTextBeingTyped) {
    choose(TOOL_TEXT);
    view->startText(100, 100);
    ASSERT_NE(view->getTextEditor(), nullptr);
    TextEditorTestPeer::commitString(view->getTextEditor(), "typed");
    expectCopies({0}, " 'typed'");
}

TEST_F(DuplicatePageGtk, theCopyShowsTheTextBeingEdited) {
    auto text = std::make_unique<Text>();
    text->setFont(XojFont("Sans", 20));
    text->setText("old");
    text->move(100, 100);
    edit([&](const DocumentWrite& write) { layerOf(0)->addElement(write, std::move(text)); });
    choose(TOOL_TEXT);
    view->startText(110, 112);
    ASSERT_NE(view->getTextEditor(), nullptr);
    expectCopies({0}, " 'old'");
}

TEST_F(DuplicatePageGtk, theCopyShowsTheShapeLabelBeingTyped) {
    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{150, 150}, 100, 80, 0}, Color(0xff000000U), {});
    const Shape* raw = shape.get();
    edit([&](const DocumentWrite& write) { layerOf(0)->addElement(write, std::move(shape)); });
    choose(TOOL_TEXT);
    ASSERT_TRUE(view->startShapeLabel(raw->getElementId(), 150, 150));
    ASSERT_NE(view->getTextEditor(), nullptr);
    TextEditorTestPeer::commitString(view->getTextEditor(), "label");
    expectCopies({0}, " shape 'label'");
}

TEST_F(DuplicatePageGtk, severalPagesKeepWhatIsSelectedAndTyped) {
    addStroke(100);
    choose(TOOL_TEXT);
    view->startText(100, 200);
    ASSERT_NE(view->getTextEditor(), nullptr);
    TextEditorTestPeer::commitString(view->getTextEditor(), "typed");
    pressKey(card(2), GDK_KEY_space, GDK_CONTROL_MASK);
    ASSERT_EQ(control->getPageController().selectedPages(), (std::vector<size_t>{0, 2}));
    expectCopies({0, 2}, " stroke@99 'typed'");
    EXPECT_EQ(control->getDocument()->getPageCount(), 5U);
}

}  // namespace
