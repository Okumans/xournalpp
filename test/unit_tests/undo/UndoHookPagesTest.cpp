/*
 * Xournal++
 *
 * Which pages the hook of the undo history reports, for the edits the events are made of
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "gui/GladeSearchpath.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/PageRef.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/EditRecorder.h"
#include "undo/ElementSteps.h"
#include "undo/MoveUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "util/Registration.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {

using Pages = std::vector<size_t>;

/// The numbers of the pages of the document which the hook got, one list per call
struct Fixture {
    GladeSearchpath paths;
    std::unique_ptr<Control> control;
    std::vector<PageRef> page;
    std::vector<Pages> calls;
    xoj::util::Registration hook;

    Fixture() {
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        control = std::make_unique<Control>(nullptr, &paths);
        for (int i = 0; i < 3; ++i) {
            page.push_back(std::make_shared<XojPage>(600.0, 600.0));
            control->getDocument()->addPage(xoj::test::writeTo(*control->getDocument()), page.back());
        }
        hook = control->getUndoRedoHandler()->addPostActionListener([this](const std::vector<PageRef>& pages) {
            Pages numbers;
            for (const PageRef& p: pages) {
                if (const size_t n = control->getDocument()->indexOf(p); p && n != npos) {
                    numbers.push_back(n);
                }
            }
            calls.push_back(std::move(numbers));
        });
    }

    UndoRedoHandler& undo() { return *control->getUndoRedoHandler(); }

    /// What the last change reported
    Pages last() {
        EXPECT_FALSE(calls.empty());
        return calls.empty() ? Pages{} : calls.back();
    }

    Layer& layer(size_t i) { return *page[i]->getSelectedLayer(); }

    static ElementPtr stroke() {
        auto s = std::make_unique<Stroke>();
        s->addPoint(Point(1, 1));
        s->addPoint(Point(2, 2));
        s->setWidth(1);
        return s;
    }

    Element* addStroke(size_t i) {
        auto s = stroke();
        Element* raw = s.get();
        layer(i).addElement(xoj::test::writeTo(layer(i)), std::move(s));
        return raw;
    }

    /// Checks `expected` for the action, its undo and its redo
    void expectEachTime(UndoActionPtr action, const Pages& expected) {
        calls.clear();
        undo().addUndoAction(std::move(action));
        EXPECT_EQ(last(), expected) << "add";
        undo().undo();
        EXPECT_EQ(last(), expected) << "undo";
        undo().redo();
        EXPECT_EQ(last(), expected) << "redo";
        EXPECT_EQ(calls.size(), 3U);
    }
};

TEST(UndoHookPages, anAddedElement) {
    Fixture f;
    EditRecorder edit(*f.control->getDocument());
    edit.insert(f.page[1], f.layer(1), f.stroke());
    f.expectEachTime(edit.finish("Draw stroke"), {1});
}

TEST(UndoHookPages, anEditOfAnElement) {
    Fixture f;
    Element* e = f.addStroke(2);
    f.expectEachTime(std::make_unique<MoveUndoAction>(f.page[2], std::vector<Element*>{e}, 5.0, 5.0), {2});
}

TEST(UndoHookPages, hooksRunInTheOrderTheyWereAddedAndEndWithTheirRegistration) {
    Fixture f;
    std::vector<int> order;
    auto first = f.undo().addPostActionListener([&](const std::vector<PageRef>&) { order.push_back(1); });
    auto second = f.undo().addPostActionListener([&](const std::vector<PageRef>&) { order.push_back(2); });
    xoj::undo::insertAsStep(*f.control->getDocument(), *f.control->getUndoRedoHandler(), f.page[0], f.layer(0),
                            f.stroke());
    EXPECT_EQ(order, (std::vector<int>{1, 2}));
    first.reset();
    order.clear();
    f.undo().undo();
    EXPECT_EQ(order, std::vector<int>{2});
}

TEST(UndoHookPages, aMovedPage) {
    Fixture f;
    EditRecorder edit(*f.control->getDocument());
    edit.movePages({f.page[0]}, 3);
    // The step names no page: the list of pages changed, no page did
    f.expectEachTime(edit.finish("Move page"), {});
}

TEST(UndoHookPages, aPastedGroup) {
    Fixture f;
    EditRecorder edit(*f.control->getDocument());
    InsertionOrder pasted;
    pasted.emplace_back(f.stroke());
    pasted.emplace_back(f.stroke());
    edit.insert(f.page[1], f.layer(1), std::move(pasted));
    f.expectEachTime(edit.finish("Paste"), {1});
}

TEST(UndoHookPages, anErasedElement) {
    Fixture f;
    Element* e = f.addStroke(0);
    EditRecorder edit(*f.control->getDocument());
    const Element* gone[] = {e};
    edit.remove(f.page[0], f.layer(0), gone);
    f.expectEachTime(edit.finish("Erase stroke"), {0});
}

TEST(UndoHookPages, aRecognizedShape) {
    Fixture f;
    EditRecorder edit(*f.control->getDocument());
    auto s = std::make_unique<Stroke>();
    s->addPoint(Point(1, 1));
    s->setWidth(1);
    edit.insert(f.page[2], f.layer(2), std::move(s));
    f.expectEachTime(edit.finish("Draw shape"), {2});
}

}  // namespace
