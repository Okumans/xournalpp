/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * A selection refers to elements which are on their layer: what takes one of them off tells it before
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "control/tools/BindingFollower.h"
#include "control/tools/EditSelectionContents.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/EditRecorder.h"

#include "DocumentEdit.h"

namespace {

class SelectionOnLayer: public ::testing::Test {
protected:
    SelectionOnLayer(): page(std::make_shared<XojPage>(400.0, 400.0)), layer(page->getSelectedLayer()) {
        for (const char name: std::string("abcde")) {
            layer->addElement(xoj::test::writeTo(*layer), stroke(name));
        }
    }

    ElementPtr stroke(char name) {
        auto s = std::make_unique<Stroke>();
        s->setWidth(1);
        const double y = 20.0 * static_cast<double>(names.size() + 1);
        s->addPoint(Point(10, y));
        s->addPoint(Point(90, y));
        names.emplace_back(s.get(), name);
        return s;
    }

    Element* at(size_t i) const { return layer->getElements()[i].get(); }

    std::string on(const Layer* l) const {
        std::string all;
        for (const Element* e: l->getElementsView()) {
            for (const auto& [element, name]: names) {
                if (element == e) {
                    all += name;
                }
            }
        }
        return all;
    }

    /// A selection of b and d
    std::unique_ptr<EditSelectionContents> select() {
        auto s = std::make_unique<EditSelectionContents>(xoj::util::Rectangle<double>{0, 0, 100, 100},
                                                         xoj::util::Rectangle<double>{0, 0, 100, 100}, page, layer,
                                                         nullptr);
        s->setElements({{at(1), 1}, {at(3), 3}});
        return s;
    }

    PageRef page;
    Layer* layer;
    std::vector<std::pair<const Element*, char>> names;
};
}  // namespace

TEST_F(SelectionOnLayer, itIsToldBeforeAnElementLeaves) {
    DocumentHandler handler;
    Document document(&handler);
    document.addPage(xoj::test::writeTo(document), page);
    EditRecorder recorder(document);
    Layer other;
    std::vector<ElementPtr> kept;  // What was taken off lives on
    std::unique_ptr<Layer> removed;

    const std::vector<std::pair<const char*, std::function<void()>>> ways = {
            {"removeElement", [&] { kept.push_back(layer->removeElement(xoj::test::writeTo(*layer), at(1)).e); }},
            {"removeElementAt",
             [&] { kept.push_back(layer->removeElementAt(xoj::test::writeTo(*layer), at(1), 1).e); }},
            {"removeElementAt, moved since",
             [&] { kept.push_back(layer->removeElementAt(xoj::test::writeTo(*layer), at(1), 4).e); }},
            {"removeElementsAt",
             [&] {
                 for (auto& [e, pos]:
                      layer->removeElementsAt(xoj::test::writeTo(*layer),
                                              {InsertionPositionRef(at(0), 0), InsertionPositionRef(at(1), 1)})) {
                     kept.push_back(std::move(e));
                 }
             }},
            {"clearNoFree", [&] { kept = layer->clearNoFree(xoj::test::writeTo(*layer)); }},
            {"recorder, replace",
             [&] { recorder.replace(page, *layer, at(1), stroke('x'), EditRecorder::Identity::OTHER); }},
            {"recorder, remove", [&] { recorder.remove(page, *layer, std::vector<const Element*>{at(1)}); }},
            {"recorder, move", [&] { recorder.move(page, *layer, page, *layer, {InsertionPositionRef(at(1), 3)}); }},
            {"recorder, move elsewhere",
             [&] { recorder.move(page, *layer, page, other, {InsertionPositionRef(at(1))}); }},
            {"the layer leaves the page",
             [&] {
                 page->removeLayer(xoj::test::writeTo(*page), layer);
                 removed.reset(layer);
             }},
    };
    for (const auto& [name, remove]: ways) {
        SCOPED_TRACE(name);
        // Afresh
        names.clear();
        page = std::make_shared<XojPage>(400.0, 400.0);
        layer = page->getSelectedLayer();
        for (const char n: std::string("abcde")) {
            layer->addElement(xoj::test::writeTo(*layer), stroke(n));
        }
        auto selection = select();
        const Element* const wanted = at(1);
        int told = 0;
        selection->setOnElementsGone([&] {
            ++told;
            EXPECT_EQ(on(layer), "abcde") << "before it happens";
            EXPECT_EQ(selection->getElementsView().size(), 0U);
            EXPECT_EQ(selection->getHiddenElements(), nullptr);
        });
        EXPECT_TRUE(selection->getHiddenElements()->hides(wanted));
        remove();
        EXPECT_EQ(told, 1);
        EXPECT_TRUE(selection->getArea().contains(wanted->getBoundingBox().x, wanted->getBoundingBox().y))
                << "what has to be drawn again";
        // It has let go: nothing is changed or told from now on
        EXPECT_EQ(selection->setColor(Color(0xff0000U)), nullptr);
        EditRecorder nothing(document);
        selection->takeElementsOff(nothing);
        EXPECT_EQ(nothing.finish("nothing"), nullptr);
        layer->clearNoFree(xoj::test::writeTo(*layer));
        EXPECT_EQ(told, 1);
    }
}

TEST_F(SelectionOnLayer, whatHappensToOthersDoesNotEndIt) {
    auto selection = select();
    selection->setOnElementsGone([] { FAIL(); });
    // (Kept, as a new stroke could get the address of a deleted one)
    const auto c = layer->removeElement(xoj::test::writeTo(*layer), at(2));
    layer->insertElement(xoj::test::writeTo(*layer), stroke('x'), 0);
    const auto a = layer->removeElementAt(xoj::test::writeTo(*layer), at(1), 1);
    layer->insertElement(xoj::test::writeTo(*layer), stroke('y'), 1);
    EXPECT_EQ(on(layer), "xybde");
    EXPECT_EQ(selection->getElementsView().size(), 2U);
    selection.reset();
    layer->clearNoFree(xoj::test::writeTo(*layer));  // nobody is told
}

TEST_F(SelectionOnLayer, itOutlivesItsLayer) {
    auto selection = select();
    int told = 0;
    selection->setOnElementsGone([&] { ++told; });
    page->removeLayer(xoj::test::writeTo(*page), layer);
    delete layer;
    EXPECT_EQ(told, 1);
    EXPECT_EQ(selection->getSourceLayer(), nullptr);
}

TEST_F(SelectionOnLayer, itsOwnChangesOfTheOrder) {
    using Order = InsertionOrderRef;
    auto selection = select();
    selection->setOnElementsGone([] { FAIL(); });

    DocumentHandler handler;
    Document document(&handler);
    document.addPage(xoj::test::writeTo(document), page);
    EditRecorder edit(document);
    selection->arrange(edit, [](Order& order) {
        EXPECT_EQ(order[0].pos, 1);
        EXPECT_EQ(order[1].pos, 3);
    });
    EXPECT_EQ(edit.finish("nothing"), nullptr);
    selection->arrange(edit, [](Order& order) {
        order[0].pos = 3;
        order[1].pos = 4;
    });
    EXPECT_EQ(on(layer), "acebd");
    const auto arranged = edit.finish("arrange");

    Layer* above = new Layer();
    above->addElement(xoj::test::writeTo(*above), stroke('x'));
    page->addLayer(xoj::test::writeTo(*page), above);
    selection->moveToLayer(edit, above);
    const auto moved = edit.finish("move");
    EXPECT_EQ(on(layer), "ace");
    EXPECT_EQ(on(above), "xbd");
    EXPECT_EQ(selection->getSourceLayer(), above);

    // Undo is a removal for the selection
    int told = 0;
    selection->setOnElementsGone([&] { ++told; });
    moved->undo(document, nullptr);
    EXPECT_EQ(on(layer), "acebd");
    EXPECT_EQ(told, 1);
    arranged->undo(document, nullptr);
    EXPECT_EQ(on(layer), "abcde");
}

TEST_F(SelectionOnLayer, copiesLieBelowTheirOriginals) {
    auto selection = select();
    std::vector<const Element*> originals{at(1), at(3)};
    DocumentHandler handler;
    Document document(&handler);
    document.addPage(xoj::test::writeTo(document), page);
    EditRecorder edit(document);
    selection->continueWithCopies(edit);
    EXPECT_EQ(layer->getElements().size(), 7U);
    EXPECT_EQ(at(2), originals[0]);
    EXPECT_FALSE(selection->getHiddenElements()->hides(originals[0]));
    EXPECT_TRUE(selection->getHiddenElements()->hides(at(1)));
}

/// An arrow which follows a selected shape is changed on the layer during the gesture
TEST_F(SelectionOnLayer, aFollowingArrowWhichLeavesIsAsBefore) {
    auto box = Shape::makeClosed(ShapeKind::Rectangle, {{200, 200}, 80, 60, 0.0}, Color(0U), ShapeStyle{});
    box->setId(7);
    auto line = Shape::makeLinear(ShapeKind::Arrow, {{20, 200}, {160, 200}}, Color(0U), ShapeStyle{});
    line->setBinding(ShapeEnd::End, {7});
    const Element* target = box.get();
    Shape* arrow = line.get();
    layer->addElement(xoj::test::writeTo(*layer), std::move(box));
    layer->addElement(xoj::test::writeTo(*layer), std::move(line));
    const auto before = arrow->getPoints();
    BindingFollower follower(*layer, std::vector<const Element*>{target});
    ASSERT_TRUE(follower.update([](const Element& e) {
                            auto copy = e.clone();
                            copy->move(50, 90);
                            return copy;
                        })
                        .isValid());
    ASSERT_NE(arrow->getPoints(), before);

    const auto taken = layer->removeElement(xoj::test::writeTo(*layer), arrow);
    EXPECT_EQ(arrow->getPoints(), before);
    EXPECT_TRUE(follower.empty());
}
