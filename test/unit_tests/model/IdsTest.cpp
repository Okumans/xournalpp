/*
 * Xournal++
 *
 * Who has the id of whom among elements, layers and pages
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <memory>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Ids.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/Link.h"
#include "model/PathParameter.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "undo/EditRecorder.h"
#include "undo/UndoAction.h"

#include "DocumentEdit.h"

namespace {

// None is taken for another one, or for a number
static_assert(!std::is_convertible_v<ElementId, ShapeId> && !std::is_convertible_v<ShapeId, ElementId>);
static_assert(!std::is_convertible_v<ElementId, LayerId> && !std::is_convertible_v<LayerId, PageId>);

std::unique_ptr<Stroke> line() {
    auto s = std::make_unique<Stroke>();
    for (double x: {0., 10., 20., 30.}) {
        s->addPoint(Point(x, 5));
    }
    return s;
}

std::vector<ElementPtr> oneOfEachKind() {
    std::vector<ElementPtr> all;
    all.push_back(line());
    all.push_back(std::make_unique<Text>());
    all.push_back(std::make_unique<Image>());
    all.push_back(std::make_unique<TexImage>());
    all.push_back(std::make_unique<Link>());
    all.push_back(Shape::makeClosed(ShapeKind::Rectangle, {{50, 50}, 20, 20, 0}, Color(0U), {}));
    return all;
}

TEST(Ids, aCopyOfAnElementIsAnotherOne) {
    for (const auto& e: oneOfEachKind()) {
        SCOPED_TRACE(e->getType());
        const auto id = e->getElementId();
        EXPECT_NE(id, ElementId::NONE);
        EXPECT_NE(e->clone()->getElementId(), id);
        EXPECT_NE(e->clone()->getElementId(), e->clone()->getElementId());
        EXPECT_EQ(e->copyForOutput()->getElementId(), id);
        EXPECT_EQ(e->getElementId(), id);
    }
}

TEST(Ids, aCutOutPieceIsAnotherElement) {
    const auto s = line();
    EXPECT_NE(s->cloneSection({0, 0.5}, {1, 0.5})->getElementId(), s->getElementId());
}

TEST(Ids, aCopyOfAPageHasNoIdOfTheOriginal) {
    XojPage page(100, 100);
    Layer& layer = *page.getLayers().front();
    for (auto& e: oneOfEachKind()) {
        layer.addElement(xoj::test::writeTo(layer), std::move(e));
    }

    const XojPage copy(page);
    const auto output = page.copyForOutput();

    EXPECT_NE(copy.getId(), page.getId());
    EXPECT_EQ(output->getId(), page.getId());
    const Layer& copied = *copy.getLayersView().front();
    const Layer& written = *std::as_const(*output).getLayersView().front();
    EXPECT_NE(copied.getId(), layer.getId());
    EXPECT_EQ(written.getId(), layer.getId());
    ASSERT_EQ(copied.getElementsView().size(), layer.getElements().size());
    ASSERT_EQ(written.getElementsView().size(), layer.getElements().size());
    for (size_t i = 0; i < layer.getElements().size(); ++i) {
        const auto id = layer.getElements()[i]->getElementId();
        EXPECT_EQ(copy.findElement(id).element, nullptr);
        EXPECT_NE(copied.getElementsView()[i]->getElementId(), id);
        EXPECT_EQ(written.getElementsView()[i]->getElementId(), id);
    }
}

TEST(Ids, anElementIsFoundOnItsPage) {
    XojPage page(100, 100);
    auto first = line();
    const auto id = first->getElementId();
    EXPECT_EQ(page.findElement(id).element, nullptr);
    EXPECT_EQ(page.findElement(id).layer, nullptr);

    Layer* layer = page.getLayers().front();
    layer->addElement(xoj::test::writeTo(*layer), line());
    Element* raw = first.get();
    layer->addElement(xoj::test::writeTo(*layer), std::move(first));

    EXPECT_EQ(page.findElement(id).element, raw);
    EXPECT_EQ(page.findElement(id).layer, layer);
    EXPECT_EQ(page.findElement(ElementId::NONE).element, nullptr);
}

TEST(Ids, theRecorderHandsAnIdOnWhenItIsTold) {
    DocumentHandler handler;
    Document doc(&handler);
    const PageRef page = std::make_shared<XojPage>(100, 100);
    doc.addPage(xoj::test::writeTo(doc), page);
    Layer& layer = *page->getLayers().front();
    layer.addElement(xoj::test::writeTo(layer), line());
    const auto id = [&](size_t i = 0) { return layer.getElements()[i]->getElementId(); };
    const auto original = id();

    EditRecorder edit(doc);
    edit.replace(page, layer, layer.getElements()[0].get(), line(), EditRecorder::Identity::SAME);
    EXPECT_EQ(id(), original);
    auto changed = edit.finish("change");

    edit.replace(page, layer, layer.getElements()[0].get(), line(), EditRecorder::Identity::OTHER);
    const auto other = id();
    EXPECT_NE(other, original);
    auto replaced = edit.finish("replace");

    // Whatever undo and redo exchange
    replaced->undo(doc, nullptr);
    EXPECT_EQ(id(), original);
    changed->undo(doc, nullptr);
    EXPECT_EQ(id(), original);
    changed->redo(doc, nullptr);
    replaced->redo(doc, nullptr);
    EXPECT_EQ(id(), other);
}

TEST(Ids, differWhicheverThreadMakesThem) {
    constexpr size_t THREADS = 4, EACH = 20000;
    std::vector<std::vector<ElementId>> made(THREADS);
    std::vector<std::thread> threads;
    for (auto& ids: made) {
        threads.emplace_back([&ids] {
            for (size_t i = 0; i < EACH; ++i) {
                ids.push_back(newElementId());
            }
        });
    }
    for (auto& t: threads) {
        t.join();
    }
    std::vector<ElementId> all;
    for (const auto& ids: made) {
        all.insert(all.end(), ids.begin(), ids.end());
    }
    std::sort(all.begin(), all.end());
    EXPECT_EQ(std::adjacent_find(all.begin(), all.end()), all.end());
}

}  // namespace
