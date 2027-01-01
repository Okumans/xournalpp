/*
 * Xournal++
 *
 * Edits of a document without a window: all of it or nothing, one undo step, and what a function sees and may do. The
 * rules are the ones which src/core/control/edit/Transaction.h names
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "control/edit/DocumentEditor.h"
#include "control/edit/WorkInProgress.h"
#include "control/xojfile/SaveHandler.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/DocumentListener.h"
#include "model/Layer.h"
#include "model/PageListener.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/OutputStream.h"

#include "DocumentEdit.h"
#include "filesystem.h"

using namespace xoj::edit;

namespace {

constexpr Color RED(0xffff0000U);
constexpr Color BLUE(0xff0000ffU);

struct Work: WorkInProgress {
    bool isGestureHoldingElements() const override { return gesture; }
    std::optional<OpenText> getOpenText() const override { return open; }
    std::function<void()> keepSelection(const std::vector<PageRef>& pages) override {
        letGo = pages;
        return [this] { selectedAgain = onSelect ? onSelect() : true; };
    }
    bool gesture = false;
    std::optional<OpenText> open;
    std::vector<PageRef> letGo;
    std::function<bool()> onSelect;
    bool selectedAgain = false;
};

struct PageLog: PageListener {
    PageLog(const PageRef& page, int& events): events(events) { registerToHandler(page); }
    void elementChanged(const Element*) override { ++events; }
    void elementsChanged(const std::vector<const Element*>&, const Range&) override { ++events; }
    void rangeChanged(Range&) override { ++events; }
    void pageChanged() override { ++events; }
    void layerListChanged() override { ++events; }
    void layerInUseChanged() override { ++events; }
    void layersLookChanged() override { ++events; }
    int& events;
};

struct DocumentLog: DocumentListener {
    DocumentLog(DocumentHandler& handler, int& events): events(events) { registerListener(&handler); }
    ~DocumentLog() override { unregisterListener(); }
    void documentChanged(DocumentChangeType) override { ++events; }
    void pageSizeChanged(size_t) override { ++events; }
    void pageChanged(size_t) override { ++events; }
    void pageInserted(size_t, const PageRef&) override { ++events; }
    void pageDeleted(size_t) override { ++events; }
    void pageMoved(size_t, size_t) override { ++events; }
    void pageListChanged() override { ++events; }
    int& events;
};

std::string saved(const Document& doc) {
    struct StringOutput: OutputStream {
        std::string data;
        void write(const char* d, size_t n) override { data.append(d, n); }
        void close() override {}
    } out;
    SaveHandler save;
    {
        std::shared_lock lock(doc);
        save.prepareSave(&doc, fs::path("editor-test.xopp"));
    }
    save.saveTo(&out);
    return out.data;
}

/// Two pages with two layers of three strokes each
class DocumentEditorTest: public ::testing::Test {
protected:
    DocumentEditorTest(): doc(&handler), undoRedo(doc, nullptr), editor(doc, undoRedo, work) {
        for (int p = 0; p < 2; ++p) {
            auto page = std::make_shared<XojPage>(500, 500, true);
            for (int l = 0; l < 2; ++l) {
                page->addLayer(xoj::test::writeTo(*page), new Layer());
                Layer& layer = *page->getLayers().back();
                for (int i = 0; i < 3; ++i) {
                    layer.addElement(xoj::test::writeTo(layer), stroke());
                }
            }
            doc.addPage(xoj::test::writeTo(doc), page);
            pages.push_back(page);
        }
        layer = pages[0]->getLayers()[0];
        for (const Element* e: layer->getElementsView()) {
            ids.push_back(e->getElementId());
        }
        elsewhere = pages[1]->getLayers()[1]->getElements()[1]->getElementId();
        before = saved(doc);
        for (const PageRef& page: pages) {
            pageLogs.push_back(std::make_unique<PageLog>(page, events));
        }
        documentLog.emplace(handler, events);
    }

    ElementPtr stroke() {
        auto s = std::make_unique<Stroke>();
        s->addPoint(Point(++counter, 1));
        s->addPoint(Point(counter, 2));
        s->setWidth(1);
        return s;
    }

    EditResult edit(const DocumentEditor::Edit& fn) { return editor.edit("Edit", fn); }

    void expectNothingHappened() {
        EXPECT_EQ(saved(doc), before);
        EXPECT_FALSE(undoRedo.canUndo());
        EXPECT_EQ(events, 0);
        EXPECT_TRUE(work.letGo.empty());
        EXPECT_TRUE(doc.try_lock()) << "the lock is still held";
        doc.unlock();
    }
    /// One step does it all, back and forth
    void expectOneStep() {
        const std::string after = saved(doc);
        EXPECT_NE(after, before);
        ASSERT_TRUE(undoRedo.canUndo());
        for (int i = 0; i < 2; ++i) {
            undoRedo.undo();
            EXPECT_EQ(saved(doc), before);
            EXPECT_FALSE(undoRedo.canUndo());
            undoRedo.redo();
            EXPECT_EQ(saved(doc), after);
            EXPECT_FALSE(undoRedo.canRedo());
        }
    }
    std::vector<ElementId> onLayer(const Layer& l) const {
        std::vector<ElementId> found;
        for (const Element* e: l.getElementsView()) {
            found.push_back(e->getElementId());
        }
        return found;
    }

    DocumentHandler handler;
    Document doc;
    UndoRedoHandler undoRedo;
    Work work;
    DocumentEditor editor;
    std::vector<PageRef> pages;
    Layer* layer = nullptr;      ///< The lower one of the first page
    std::vector<ElementId> ids;  ///< On it
    ElementId elsewhere = ElementId::NONE;
    std::string before;
    int events = 0;
    std::vector<std::unique_ptr<PageLog>> pageLogs;
    std::optional<DocumentLog> documentLog;
    double counter = 0;
};

TEST_F(DocumentEditorTest, everythingIsChangedAtOnceInOneStep) {
    const Element* old = layer->getElements()[0].get();
    ElementId added = ElementId::NONE;
    const auto result = edit([&](Transaction& t) {
        t.change(ids[0])->setColor(RED);
        t.change(elsewhere)->move(5, 5);
        EXPECT_TRUE(t.remove(ids[1]));
        added = t.insert(layer->getId(), stroke(), 0);
        t.setPageSize(pages[1]->getId(), {300, 200});
        const LayerId above = t.insertLayer(pages[0]->getId(), std::make_unique<Layer>(), 2);
        EXPECT_NE(t.insert(above, stroke()), ElementId::NONE);

        EXPECT_EQ(saved(doc), before) << "nobody else sees it yet";
        EXPECT_EQ(events, 0);
        return true;
    });
    EXPECT_EQ(result, EditResult::DONE);
    EXPECT_GT(events, 0);
    EXPECT_EQ(onLayer(*layer), (std::vector{added, ids[0], ids[2]}));
    EXPECT_NE(layer->getElements()[1].get(), old) << "a copy has taken its place";
    EXPECT_EQ(layer->getElements()[1]->getColor(), RED);
    EXPECT_EQ(pages[1]->getWidth(), 300);
    EXPECT_EQ(pages[0]->getLayerCount(), 3U);
    EXPECT_NE(undoRedo.undoDescription().find("Edit"), std::string::npos);
    expectOneStep();
    EXPECT_EQ(work.letGo.size(), 2U);
    EXPECT_TRUE(work.selectedAgain);
}

TEST_F(DocumentEditorTest, listenersAreToldAfterTheStepIsThereAndTheLockIsFree) {
    struct Asks: PageListener {
        explicit Asks(const PageRef& page) { registerToHandler(page); }
        void elementChanged(const Element*) override { ask(); }
        void elementsChanged(const std::vector<const Element*>&, const Range&) override { ask(); }
        std::function<void()> ask;
    } asks(pages[0]);
    int asked = 0;
    asks.ask = [&] {
        ++asked;
        EXPECT_TRUE(undoRedo.canUndo());
        EXPECT_TRUE(doc.try_lock());
        doc.unlock();
        EXPECT_FALSE(work.selectedAgain);
        EXPECT_EQ(edit([](Transaction&) { return true; }), EditResult::NESTED);
    };
    edit([&](Transaction& t) {
        t.change(ids[0])->setColor(RED);
        t.setUndoText("Red");
        return true;
    });
    EXPECT_NE(undoRedo.undoDescription().find("Red"), std::string::npos);
    EXPECT_GT(asked, 0);
    EXPECT_TRUE(work.selectedAgain);
}

/// Uses everything there is
void changeALot(Transaction& t, const std::vector<PageRef>& pages, const std::vector<ElementId>& ids, ElementPtr one,
                ElementPtr two) {
    const PageId first = pages[0]->getId();
    const PageId second = pages[1]->getId();
    t.change(ids[0])->setColor(RED);
    t.remove(ids[1]);
    t.insert(pages[0]->getLayers()[0]->getId(), std::move(one), 1);
    const LayerId added = t.insertLayer(first, std::make_unique<Layer>(), 0);
    t.insert(added, std::move(two));
    t.moveLayer(added, 2);
    t.removeLayer(pages[0]->getLayers()[1]->getId());
    auto page = std::make_shared<XojPage>(100, 100, true);
    page->addLayer(xoj::test::writeTo(*page), new Layer());
    t.insertPage(page, 1);
    t.movePages({second}, 0);
    t.setPageSize(first, {10, 10});
    t.removePages({second});
}

TEST_F(DocumentEditorTest, cancelledNothingHasHappened) {
    EXPECT_EQ(edit([&](Transaction& t) {
                  changeALot(t, pages, ids, stroke(), stroke());
                  return false;
              }),
              EditResult::CANCELLED);
    expectNothingHappened();
}

TEST_F(DocumentEditorTest, anExceptionReachesTheCallerAndNothingHasHappened) {
    EXPECT_THROW(edit([&](Transaction& t) -> bool {
                     changeALot(t, pages, ids, stroke(), stroke());
                     throw std::runtime_error("in the middle");
                 }),
                 std::runtime_error);
    expectNothingHappened();
    // And the next one is not taken for a nested one
    EXPECT_EQ(edit([](Transaction&) { return true; }), EditResult::NOTHING);
}

TEST_F(DocumentEditorTest, aLotAtOnceIsOneStep) {
    EXPECT_EQ(edit([&](Transaction& t) {
                  changeALot(t, pages, ids, stroke(), stroke());
                  return true;
              }),
              EditResult::DONE);
    EXPECT_EQ(doc.getPageCount(), 2U);
    EXPECT_EQ(pages[0]->getWidth(), 10);
    expectOneStep();
}

TEST_F(DocumentEditorTest, whatChangesNothingMakesNoStep) {
    EXPECT_EQ(edit([](Transaction&) { return true; }), EditResult::NOTHING);
    EXPECT_EQ(edit([&](Transaction& t) {
                  const PageId page = pages[0]->getId();
                  Element* e = t.change(ids[0]);
                  const Color color = e->getColor();
                  e->setColor(RED);
                  e->setColor(color);
                  t.remove(t.insert(layer->getId(), stroke()));
                  const LayerId made = t.insertLayer(page, std::make_unique<Layer>(), 1);
                  t.insert(made, stroke());
                  t.removeLayer(made);
                  auto added = std::make_shared<XojPage>(100, 100, true);
                  added->addLayer(xoj::test::writeTo(*added), new Layer());
                  t.removePages({t.insertPage(added, 0)});
                  t.setPageSize(page, *t.getPageSize(page));
                  t.setBackground(page, *t.getBackground(page));
                  t.movePages({page}, 0);
                  return true;
              }),
              EditResult::NOTHING);
    expectNothingHappened();
}

TEST_F(DocumentEditorTest, anElementIsCopiedOnceAndKeepsItsId) {
    edit([&](Transaction& t) {
        Element* copy = t.change(ids[0]);
        EXPECT_NE(copy, layer->getElements()[0].get());
        EXPECT_EQ(copy->getElementId(), ids[0]);
        copy->setColor(RED);
        EXPECT_EQ(t.change(ids[0]), copy);
        EXPECT_EQ(t.find(ids[0]), copy);
        EXPECT_EQ(t.getElements(layer->getId())[0], copy);
        EXPECT_EQ(t.find(ids[1]), layer->getElements()[1].get()) << "nobody asked to change it";
        t.change(ids[0])->move(3, 0);
        return true;
    });
    EXPECT_EQ(layer->getElements()[0]->getColor(), RED);
    EXPECT_EQ(onLayer(*layer), ids);
    expectOneStep();
}

TEST_F(DocumentEditorTest, whatIsNewHereIsChangedItself) {
    ElementPtr made = stroke();
    Element* raw = made.get();
    auto page = std::make_shared<XojPage>(100, 100, true);
    page->addLayer(xoj::test::writeTo(*page), new Layer());
    Layer& onNewPage = *page->getLayers()[0];
    onNewPage.addElement(xoj::test::writeTo(onNewPage), stroke());
    Element* came = onNewPage.getElements()[0].get();
    auto newLayer = std::make_unique<Layer>();
    newLayer->addElement(xoj::test::writeTo(*newLayer), stroke());
    Element* onNewLayer = newLayer->getElements()[0].get();
    edit([&](Transaction& t) {
        EXPECT_EQ(t.change(t.insert(layer->getId(), std::move(made))), raw);
        t.insertPage(page, 1);
        EXPECT_EQ(t.change(came->getElementId()), came);
        t.insertLayer(pages[0]->getId(), std::move(newLayer), 0);
        EXPECT_EQ(t.change(onNewLayer->getElementId()), onNewLayer);
        t.insert(onNewPage.getId(), stroke(), 0);
        EXPECT_EQ(t.getElements(onNewPage.getId()).size(), 2U);
        return true;
    });
    EXPECT_EQ(layer->getElements().back().get(), raw);
    EXPECT_EQ(doc.getPage(1), page);
    EXPECT_EQ(onNewPage.getElementsView().size(), 2U);
    expectOneStep();
}

TEST_F(DocumentEditorTest, whatIsGoneIsNotFoundAndTheReasonIsTold) {
    edit([&](Transaction& t) {
        t.remove(ids[0]);
        EXPECT_EQ(t.find(ids[0]), nullptr);
        EXPECT_EQ(t.whyNot(), Refusal::GONE);
        EXPECT_NE(t.find(ids[1]), nullptr);
        EXPECT_EQ(t.whyNot(), Refusal::NONE);
        EXPECT_EQ(t.change(ids[0]), nullptr);
        EXPECT_EQ(t.whyNot(), Refusal::GONE);
        EXPECT_FALSE(t.remove(ids[0]));
        EXPECT_EQ(t.getElements(layer->getId()).size(), 2U);

        t.removeLayer(layer->getId());
        EXPECT_EQ(t.change(ids[1]), nullptr);
        EXPECT_EQ(t.insert(layer->getId(), stroke()), ElementId::NONE);
        EXPECT_EQ(t.whyNot(), Refusal::GONE);

        t.removePages({pages[1]->getId()});
        EXPECT_EQ(t.change(elsewhere), nullptr);
        EXPECT_FALSE(t.setPageSize(pages[1]->getId(), {1, 1}));
        EXPECT_FALSE(t.removePages({pages[1]->getId(), pages[0]->getId()}));
        EXPECT_EQ(t.whyNot(), Refusal::GONE);
        EXPECT_FALSE(t.removePages({pages[0]->getId()}));
        EXPECT_EQ(t.whyNot(), Refusal::NOT_POSSIBLE) << "a document needs a page";
        EXPECT_EQ(t.insert(pages[0]->getLayers()[1]->getId(), nullptr), ElementId::NONE);
        EXPECT_EQ(t.whyNot(), Refusal::NOT_POSSIBLE);
        return false;
    });
    expectNothingHappened();
}

TEST_F(DocumentEditorTest, manyAreFoundOnAllPages) {
    size_t count = 0;
    edit([&](Transaction& t) {
        for (const PageId page: t.getPages()) {
            for (const LayerId l: t.getLayers(page)) {
                for (const Element* e: t.getElements(l)) {
                    t.change(e->getElementId())->setColor(BLUE);
                    ++count;
                }
            }
        }
        return true;
    });
    EXPECT_EQ(count, 12U);
    for (const PageRef& page: pages) {
        for (const Layer* l: page->getLayersView()) {
            for (const Element* e: l->getElementsView()) {
                EXPECT_EQ(e->getColor(), BLUE);
            }
        }
    }
    expectOneStep();
}

TEST_F(DocumentEditorTest, aPlaceIsTheOneInTheListAsTheFunctionSeesIt) {
    std::vector<ElementId> want;
    edit([&](Transaction& t) {
        const LayerId l = layer->getId();
        t.remove(ids[0]);
        const ElementId a = t.insert(l, stroke(), 1);  // 1 a 2
        const ElementId b = t.insert(l, stroke(), 0);  // b 1 a 2
        const ElementId c = t.insert(l, stroke());     // b 1 a 2 c
        t.remove(ids[2]);
        const ElementId d = t.insert(l, stroke(), 3);  // b 1 a d c
        t.remove(b);
        const ElementId e = t.insert(l, stroke(), 99);  // 1 a d c e
        t.change(ids[1])->setColor(RED);
        want = {ids[1], a, d, c, e};
        std::vector<ElementId> seen;
        for (const Element* x: t.getElements(l)) {
            seen.push_back(x->getElementId());
        }
        EXPECT_EQ(seen, want);
        return true;
    });
    EXPECT_EQ(onLayer(*layer), want);
    expectOneStep();
}

TEST_F(DocumentEditorTest, aRemovedPageComesBackAsItWas) {
    edit([&](Transaction& t) {
        t.change(elsewhere)->setColor(RED);
        t.setPageSize(pages[1]->getId(), {10, 10});
        t.insert(pages[1]->getLayers()[0]->getId(), stroke());
        return t.removePages({pages[1]->getId()});
    });
    EXPECT_EQ(doc.getPageCount(), 1U);
    expectOneStep();
}

TEST_F(DocumentEditorTest, theLayerInUseStaysAndUndoKnowsIt) {
    const PageRef& page = pages[0];
    page->setSelectedLayerId(xoj::test::writeTo(*page), 1);
    edit([&](Transaction& t) {
        EXPECT_EQ(t.getLayerInUse(page->getId()), layer->getId());
        t.insertLayer(page->getId(), std::make_unique<Layer>(), 0);
        return true;
    });
    EXPECT_EQ(page->getSelectedLayer(), layer);
    undoRedo.undo();
    EXPECT_EQ(page->getSelectedLayer(), layer);

    edit([&](Transaction& t) { return t.removeLayer(layer->getId()); });
    EXPECT_EQ(page->getSelectedLayerId(), 1U);
    undoRedo.undo();
    EXPECT_EQ(page->getSelectedLayer(), layer);

    page->setSelectedLayerId(xoj::test::writeTo(*page), 0);
    edit([&](Transaction& t) { return t.moveLayer(layer->getId(), 1); });
    EXPECT_EQ(page->getSelectedLayerId(), 0U) << "the background";
    undoRedo.undo();
    EXPECT_EQ(page->getSelectedLayerId(), 0U);
}

TEST_F(DocumentEditorTest, anEmptyLayerTakesThePlaceOfTheLastOne) {
    edit([&](Transaction& t) {
        const PageId page = pages[0]->getId();
        for (const LayerId l: t.getLayers(page)) {
            EXPECT_TRUE(t.removeLayer(l));
        }
        EXPECT_EQ(t.getLayers(page).size(), 1U);
        EXPECT_EQ(t.getLayerInUse(page), t.getLayers(page)[0]);
        t.insert(t.getLayers(page)[0], stroke());
        return true;
    });
    EXPECT_EQ(pages[0]->getLayerCount(), 1U);
    EXPECT_EQ(pages[0]->getSelectedLayerId(), 1U);
    EXPECT_EQ(pages[0]->getLayers()[0]->getElementsView().size(), 1U);
    expectOneStep();
}

TEST_F(DocumentEditorTest, whatIsOpenInTheTextEditorIsBusy) {
    work.open = WorkInProgress::OpenText{pages[0]->getId(), layer->getId(), ids[1]};
    EXPECT_EQ(edit([&](Transaction& t) {
                  EXPECT_NE(t.find(ids[1]), nullptr);
                  EXPECT_EQ(t.change(ids[1]), nullptr);
                  EXPECT_EQ(t.whyNot(), Refusal::BUSY);
                  EXPECT_FALSE(t.remove(ids[1]));
                  EXPECT_EQ(t.whyNot(), Refusal::BUSY);
                  EXPECT_FALSE(t.removeLayer(layer->getId()));
                  EXPECT_EQ(t.whyNot(), Refusal::BUSY);
                  EXPECT_FALSE(t.removePages({pages[0]->getId()}));
                  EXPECT_EQ(t.whyNot(), Refusal::BUSY);
                  return true;
              }),
              EditResult::NOTHING);
    expectNothingHappened();
    EXPECT_EQ(edit([&](Transaction& t) {
                  t.change(ids[0])->setColor(RED);
                  return true;
              }),
              EditResult::DONE)
            << "the others are free";
}

TEST_F(DocumentEditorTest, whatTheUserTakesMeanwhileIsNotTakenAway) {
    const auto change = [&](Transaction& t) {
        t.change(ids[0])->setColor(RED);
        t.insert(pages[1]->getLayers()[0]->getId(), stroke());
        return true;
    };
    EXPECT_EQ(edit([&](Transaction& t) {
                  work.open = WorkInProgress::OpenText{pages[0]->getId(), layer->getId(), ids[0]};
                  return change(t);
              }),
              EditResult::BUSY);
    work.open.reset();
    EXPECT_EQ(edit([&](Transaction& t) {
                  work.gesture = true;
                  return change(t);
              }),
              EditResult::BUSY);
    EXPECT_EQ(edit([&](Transaction&) {
                  ADD_FAILURE() << "a gesture runs";
                  return true;
              }),
              EditResult::BUSY);
    expectNothingHappened();
}

TEST_F(DocumentEditorTest, anEditInAnotherOneIsRefused) {
    EXPECT_EQ(edit([&](Transaction& t) {
                  t.change(ids[0])->setColor(RED);
                  EXPECT_EQ(edit([&](Transaction&) {
                                ADD_FAILURE();
                                return true;
                            }),
                            EditResult::NESTED);
                  return true;
              }),
              EditResult::DONE);
    expectOneStep();
}

TEST_F(DocumentEditorTest, aDocumentWhichSomebodyElseChangedIsLeftAlone) {
    EXPECT_EQ(edit([&](Transaction& t) {
                  t.change(ids[0])->setColor(RED);
                  layer->clearNoFree(DocumentWrite(doc));
                  EXPECT_EQ(t.change(ids[1]), nullptr);
                  EXPECT_EQ(t.whyNot(), Refusal::DOCUMENT_CHANGED);
                  EXPECT_EQ(t.find(ids[1]), nullptr);
                  EXPECT_TRUE(t.getElements(layer->getId()).empty());
                  EXPECT_FALSE(t.setPageSize(pages[0]->getId(), {1, 1}));
                  EXPECT_FALSE(t.removePages({pages[1]->getId()}));
                  EXPECT_FALSE(t.removeLayer(layer->getId()));
                  return true;
              }),
              EditResult::DOCUMENT_CHANGED);
    EXPECT_FALSE(undoRedo.canUndo());
    EXPECT_EQ(events, 0);
}

TEST_F(DocumentEditorTest, readersAndTheLockOfAWorkerDoNotDisturb) {
    EXPECT_EQ(edit([&](Transaction& t) {
                  t.change(ids[0])->setColor(RED);
                  // As a save does for the preview
                  std::thread([&] {
                      saved(doc);
                      const DocumentWrite write(doc);
                  }).join();
                  t.change(ids[1])->setColor(RED);
                  return true;
              }),
              EditResult::DONE);
    expectOneStep();
}

TEST_F(DocumentEditorTest, boundArrowsFollowInTheSameStep) {
    ShapeStyle style;
    style.width = 2;
    auto box = Shape::makeClosed(ShapeKind::Rectangle, {{300, 200}, 60, 40, 0.0}, RED, style);
    box->setId(12);
    const ElementId boxId = box->getElementId();
    auto line = Shape::makeLinear(ShapeKind::Arrow, {{100, 100}, {300, 200}}, RED, style);
    line->setBinding(ShapeEnd::End, {12});
    const Shape* arrow = line.get();
    layer->addElement(xoj::test::writeTo(*layer), std::move(box));
    layer->addElement(xoj::test::writeTo(*layer), std::move(line));
    xoj::shape::rerouteBindings(*layer);
    before = saved(doc);
    const auto points = arrow->getPoints();

    struct Asks: PageListener {
        explicit Asks(const PageRef& page) { registerToHandler(page); }
        void rangeChanged(Range&) override { ask(); }
        std::function<void()> ask;
    } asks(pages[0]);
    int told = 0;
    asks.ask = [&] {
        ++told;
        EXPECT_TRUE(undoRedo.canUndo());
        EXPECT_NE(arrow->getPoints(), points);
    };
    edit([&](Transaction& t) {
        t.change(boxId)->move(0, 150);
        return true;
    });
    EXPECT_EQ(told, 1);
    asks.ask = [] {};
    EXPECT_NE(arrow->getPoints(), points);
    EXPECT_FALSE(xoj::shape::rerouteBindings(*layer).isValid()) << "it is where the box is already";
    expectOneStep();
    undoRedo.undo();
    EXPECT_EQ(arrow->getPoints(), points);

    edit([&](Transaction& t) { return t.remove(boxId); });
    EXPECT_EQ(arrow->getPoints(), points) << "as with Delete it stays where it is";
    undoRedo.undo();
    EXPECT_EQ(saved(doc), before);
}

TEST_F(DocumentEditorTest, olderStepsStayRight) {
    edit([&](Transaction& t) {
        t.change(ids[0])->setColor(RED);
        t.insert(layer->getId(), stroke(), 1);
        return true;
    });
    const std::string middle = saved(doc);
    edit([&](Transaction& t) {
        t.change(ids[0])->setColor(BLUE);
        t.remove(ids[1]);
        t.moveLayer(layer->getId(), 1);
        return true;
    });
    const std::string end = saved(doc);
    for (int i = 0; i < 2; ++i) {
        undoRedo.undo();
        EXPECT_EQ(saved(doc), middle);
        undoRedo.undo();
        EXPECT_EQ(saved(doc), before);
        undoRedo.redo();
        EXPECT_EQ(saved(doc), middle);
        undoRedo.redo();
        EXPECT_EQ(saved(doc), end);
    }
}

/// Every save has all elements in one color, while the edits give all of them another one
TEST_F(DocumentEditorTest, aSaveSeesTheOldOrTheNewDocument) {
    doc.setShared();
    std::vector<ElementId> all;
    edit([&](Transaction& t) {
        for (const PageId page: t.getPages()) {
            for (const LayerId l: t.getLayers(page)) {
                for (const Element* e: t.getElements(l)) {
                    all.push_back(e->getElementId());
                    t.change(all.back())->setColor(RED);
                }
            }
        }
        return true;
    });
    const std::string red = saved(doc);
    const auto recolor = [&](Color color) {
        return edit([&](Transaction& t) {
            for (const ElementId id: all) {
                t.change(id)->setColor(color);
            }
            return true;
        });
    };
    recolor(BLUE);
    const std::string blue = saved(doc);
    ASSERT_NE(red, blue);

    std::atomic<bool> stop = false;
    std::atomic<int> mixed = 0;
    std::atomic<int> saves = 0;
    std::thread worker([&] {
        while (!stop) {
            const std::string now = saved(doc);
            if (now != red && now != blue) {
                ++mixed;
            }
            ++saves;
        }
    });
    for (int i = 0; i < 300 || saves < 50; ++i) {
        EXPECT_EQ(recolor(i % 2 == 0 ? RED : BLUE), EditResult::DONE);
        undoRedo.undo();
        undoRedo.redo();
    }
    stop = true;
    worker.join();
    EXPECT_EQ(mixed, 0);
}

}  // namespace

// ---- Moves to another place, layer or page

namespace {
std::vector<ElementId> seenOn(Transaction& t, LayerId layer) {
    std::vector<ElementId> seen;
    for (const Element* e: t.getElements(layer)) {
        seen.push_back(e->getElementId());
    }
    return seen;
}
}  // namespace

TEST_F(DocumentEditorTest, anElementMovesToAnotherPageAndStaysTheSame) {
    Layer& target = *pages[1]->getLayers()[0];
    auto want = onLayer(target);
    want.insert(want.begin() + 1, ids[1]);
    EXPECT_EQ(edit([&](Transaction& t) {
                  EXPECT_TRUE(t.move(ids[1], target.getId(), 1));
                  EXPECT_EQ(seenOn(t, target.getId()), want);
                  EXPECT_EQ(seenOn(t, layer->getId()), (std::vector{ids[0], ids[2]}));
                  EXPECT_EQ(t.getLayerOf(ids[1]), target.getId());
                  EXPECT_NE(t.find(ids[1]), nullptr);
                  t.change(ids[1])->setColor(RED);
                  return true;
              }),
              EditResult::DONE);
    EXPECT_EQ(onLayer(target), want);
    EXPECT_EQ(onLayer(*layer), (std::vector{ids[0], ids[2]}));
    EXPECT_EQ(target.getElements()[1]->getColor(), RED);
    EXPECT_EQ(work.letGo.size(), 2U);
    expectOneStep();
    undoRedo.undo();
    EXPECT_EQ(onLayer(*layer), ids);
}

TEST_F(DocumentEditorTest, anElementMovesOnItsOwnLayer) {
    edit([&](Transaction& t) {
        EXPECT_TRUE(t.move(ids[0], layer->getId()));
        EXPECT_EQ(seenOn(t, layer->getId()), (std::vector{ids[1], ids[2], ids[0]}));
        EXPECT_TRUE(t.move(ids[2], layer->getId(), 0));
        EXPECT_EQ(seenOn(t, layer->getId()), (std::vector{ids[2], ids[1], ids[0]}));
        return true;
    });
    EXPECT_EQ(onLayer(*layer), (std::vector{ids[2], ids[1], ids[0]}));
    expectOneStep();
}

TEST_F(DocumentEditorTest, aMoveToWhereItIsChangesNothing) {
    EXPECT_EQ(edit([&](Transaction& t) {
                  EXPECT_TRUE(t.move(ids[2], layer->getId()));
                  EXPECT_TRUE(t.move(ids[2], layer->getId(), 99));
                  EXPECT_TRUE(t.move(ids[1], layer->getId(), 1));
                  return true;
              }),
              EditResult::NOTHING);
    expectNothingHappened();
}

TEST_F(DocumentEditorTest, movesMixWithAllElse) {
    const LayerId second = pages[1]->getLayers()[0]->getId();
    const LayerId third = pages[0]->getLayers()[1]->getId();
    edit([&](Transaction& t) {
        t.change(ids[0])->setColor(BLUE);
        EXPECT_TRUE(t.move(ids[0], second, 0));  // changed, then moved twice
        EXPECT_TRUE(t.move(ids[0], third, 0));
        EXPECT_TRUE(t.move(ids[1], second));  // moved, then removed
        EXPECT_TRUE(t.remove(ids[1]));
        EXPECT_EQ(t.find(ids[1]), nullptr);
        EXPECT_FALSE(t.move(ids[1], third));
        EXPECT_EQ(t.whyNot(), Refusal::GONE);
        const ElementId made = t.insert(layer->getId(), stroke());  // new, then moved
        EXPECT_TRUE(t.move(made, second, 1));
        EXPECT_EQ(seenOn(t, second)[1], made);
        EXPECT_EQ(seenOn(t, third).front(), ids[0]);
        EXPECT_EQ(seenOn(t, layer->getId()), std::vector{ids[2]});
        return true;
    });
    EXPECT_EQ(onLayer(*layer), std::vector{ids[2]});
    EXPECT_EQ(pages[0]->getLayers()[1]->getElements()[0]->getColor(), BLUE);
    EXPECT_EQ(pages[1]->getLayers()[0]->getElementsView().size(), 4U);
    expectOneStep();
}

TEST_F(DocumentEditorTest, anElementMovesAwayFromALayerWhichGoes) {
    Layer& target = *pages[1]->getLayers()[1];
    edit([&](Transaction& t) {
        EXPECT_TRUE(t.move(ids[1], target.getId()));
        return t.removeLayer(layer->getId());
    });
    EXPECT_EQ(onLayer(target).back(), ids[1]);
    EXPECT_EQ(pages[0]->getLayerCount(), 1U);
    expectOneStep();
    undoRedo.undo();

    edit([&](Transaction& t) {
        EXPECT_TRUE(t.move(ids[1], target.getId()));
        return t.removePages({pages[0]->getId()});
    });
    EXPECT_EQ(onLayer(target).back(), ids[1]);
    expectOneStep();
}

TEST_F(DocumentEditorTest, anElementGoesWithTheLayerItWasMovedTo) {
    edit([&](Transaction& t) {
        EXPECT_TRUE(t.move(ids[1], pages[0]->getLayers()[1]->getId()));
        EXPECT_TRUE(t.removeLayer(pages[0]->getLayers()[1]->getId()));
        EXPECT_EQ(t.find(ids[1]), nullptr);
        EXPECT_TRUE(t.move(ids[2], pages[1]->getLayers()[1]->getId()));
        EXPECT_TRUE(t.removePages({pages[1]->getId()}));
        return true;
    });
    EXPECT_EQ(onLayer(*layer), std::vector{ids[0]});
    expectOneStep();
}

TEST_F(DocumentEditorTest, anElementMovesToALayerAndAPageWhichAreNew) {
    ElementId inNewLayer = ElementId::NONE;
    edit([&](Transaction& t) {
        auto page = std::make_shared<XojPage>(100, 100, true);
        page->addLayer(xoj::test::writeTo(*page), new Layer());
        page->getLayers()[0]->addElement(xoj::test::writeTo(*page->getLayers()[0]), stroke());
        inNewLayer = page->getLayers()[0]->getElements()[0]->getElementId();
        const PageId added = t.insertPage(page, 0);
        EXPECT_TRUE(t.move(ids[0], t.getLayers(added)[0], 0));
        EXPECT_TRUE(t.move(inNewLayer, layer->getId(), 0));  // and one of it to an old one
        const LayerId above = t.insertLayer(pages[0]->getId(), std::make_unique<Layer>(), 2);
        EXPECT_TRUE(t.move(ids[1], above));
        return true;
    });
    EXPECT_EQ(onLayer(*layer), (std::vector{inNewLayer, ids[2]}));
    EXPECT_EQ(onLayer(*doc.getPage(0)->getLayers()[0]), std::vector{ids[0]});
    EXPECT_EQ(onLayer(*pages[0]->getLayers()[2]), std::vector{ids[1]});
    expectOneStep();
}

TEST_F(DocumentEditorTest, aMoveWhichCannotBeIsRefused) {
    work.open = WorkInProgress::OpenText{pages[0]->getId(), layer->getId(), ids[1]};
    edit([&](Transaction& t) {
        const LayerId other = pages[1]->getLayers()[0]->getId();
        EXPECT_FALSE(t.move(ids[1], other));
        EXPECT_EQ(t.whyNot(), Refusal::BUSY);
        EXPECT_FALSE(t.move(ids[0], LayerId::NONE));
        EXPECT_EQ(t.whyNot(), Refusal::GONE);
        EXPECT_FALSE(t.move(ElementId::NONE, other));
        EXPECT_EQ(t.whyNot(), Refusal::GONE);
        EXPECT_FALSE(t.move(ids[0], other, -7));
        EXPECT_EQ(t.whyNot(), Refusal::NOT_POSSIBLE);
        return true;
    });
    expectNothingHappened();
}

// ---- Many pages in one step

namespace {
constexpr size_t MANY = 500;

/// A list of the pages, kept by what the listeners are told, as the sidebar and the canvas have one
struct PageList: DocumentListener {
    PageList(Document& doc, DocumentHandler& handler, UndoRedoHandler& undoRedo, DocumentEditor& editor):
            doc(doc), undoRedo(undoRedo), editor(editor), pages(inDocument()) {
        registerListener(&handler);
    }
    ~PageList() override { unregisterListener(); }

    void pageInserted(size_t number, const PageRef& page) override {
        look();
        ++inserted;
        ASSERT_LE(number, pages.size());
        pages.insert(pages.begin() + static_cast<std::ptrdiff_t>(number), page);
    }
    void pageDeleted(size_t number) override {
        look();
        ++deleted;
        ASSERT_LT(number, pages.size());
        pages.erase(pages.begin() + static_cast<std::ptrdiff_t>(number));
    }
    void pageMoved(size_t from, size_t to) override {
        look();
        const PageRef page = pages.at(from);
        pages.erase(pages.begin() + static_cast<std::ptrdiff_t>(from));
        pages.insert(pages.begin() + static_cast<std::ptrdiff_t>(to), page);
    }
    void pageListChanged() override {
        lookAtDocument();
        ++changed;
        EXPECT_EQ(pages, inDocument()) << "now the list is right";
    }

    /// Whoever is told of a page finds the document as it will stay, unlocked, and cannot start an edit
    void look() {
        lookAtDocument();
        EXPECT_NE(editor.edit("Another", [](Transaction&) { return true; }), EditResult::NOTHING);
    }
    void lookAtDocument() {
        EXPECT_TRUE(doc.try_lock());
        doc.unlock();
        EXPECT_EQ(doc.getPageCount(), expected);
        EXPECT_TRUE(undoRedo.canUndo() || undoRedo.canRedo());
    }
    std::vector<PageRef> inDocument() const {
        std::vector<PageRef> list;
        for (size_t i = 0; i < doc.getPageCount(); ++i) {
            list.push_back(doc.getPage(i));
        }
        return list;
    }

    Document& doc;
    UndoRedoHandler& undoRedo;
    DocumentEditor& editor;
    std::vector<PageRef> pages;
    size_t expected = 0;  ///< The number of pages of the document when something is told
    int inserted = 0;
    int deleted = 0;
    int changed = 0;
};

/// A page which is in no document, with a layer and a stroke
PageRef newPage(double width, ElementPtr element) {
    auto page = std::make_shared<XojPage>(width, 100, true);
    page->addLayer(xoj::test::writeTo(*page), new Layer());
    Layer& layer = *page->getLayers().front();
    layer.addElement(xoj::test::writeTo(layer), std::move(element));
    return page;
}
}  // namespace

TEST_F(DocumentEditorTest, manyPagesOneAfterTheOtherAreOneStep) {
    PageList list(doc, handler, undoRedo, editor);
    list.expected = 2 + MANY;
    EXPECT_EQ(edit([&](Transaction& t) {
                  for (size_t i = 0; i < MANY; ++i) {
                      t.insertPage(newPage(10 + static_cast<double>(i), stroke()), 1 + i);
                  }
                  EXPECT_EQ(t.getPages().size(), 2 + MANY);
                  EXPECT_EQ(doc.getPageCount(), 2U) << "nobody else sees them yet";
                  return true;
              }),
              EditResult::DONE);
    EXPECT_EQ(list.inserted, static_cast<int>(MANY));
    EXPECT_EQ(list.changed, 1) << "what follows the whole list is told once";
    EXPECT_EQ(doc.getPage(0), pages[0]);
    EXPECT_EQ(doc.getPage(1)->getWidth(), 10);
    EXPECT_EQ(doc.getPage(MANY)->getWidth(), 9 + static_cast<double>(MANY));
    EXPECT_EQ(doc.getPage(1 + MANY), pages[1]);

    list.expected = 2;
    undoRedo.undo();
    EXPECT_EQ(saved(doc), before);
    EXPECT_FALSE(undoRedo.canUndo());
    EXPECT_EQ(list.deleted, static_cast<int>(MANY));
    EXPECT_EQ(list.changed, 2);
    list.expected = 2 + MANY;
    undoRedo.redo();
    EXPECT_EQ(list.inserted, 2 * static_cast<int>(MANY));
    EXPECT_EQ(list.changed, 3);
    list.unregisterListener();
    expectOneStep();
}

TEST_F(DocumentEditorTest, aPageOfAnotherDocumentIsRefused) {
    Document other(nullptr);
    const PageRef page = newPage(10, stroke());
    other.addPage(xoj::test::writeTo(other), page);
    edit([&](Transaction& t) {
        EXPECT_EQ(t.insertPage(page, 0), PageId::NONE);
        EXPECT_EQ(t.whyNot(), Refusal::NOT_POSSIBLE);
        EXPECT_EQ(t.insertPage(pages[0], 0), PageId::NONE);
        return true;
    });
    expectNothingHappened();
    // That document has given it away
    other.clear(xoj::test::writeTo(other));
    edit([&](Transaction& t) { return t.insertPage(page, 0) == page->getId(); });
    EXPECT_EQ(doc.getPage(0), page);
    EXPECT_EQ(page->getDocument(), &doc);
    expectOneStep();
}

TEST_F(DocumentEditorTest, manyPagesTogetherAreOneStep) {
    std::vector<PageRef> made;
    for (size_t i = 0; i < MANY; ++i) {
        made.push_back(newPage(10 + static_cast<double>(i), stroke()));
    }
    PageList list(doc, handler, undoRedo, editor);
    list.expected = 2 + MANY;
    EXPECT_EQ(edit([&](Transaction& t) {
                  EXPECT_TRUE(t.insertPages(made, 1));
                  EXPECT_EQ(t.getPages()[1], made.front()->getId());
                  EXPECT_EQ(t.getPages()[MANY], made.back()->getId());
                  // They are like any other page of the edit
                  const ElementId first = made[0]->getLayers()[0]->getElements()[0]->getElementId();
                  t.change(first)->setColor(RED);
                  EXPECT_TRUE(t.move(first, layer->getId()));
                  return t.setPageSize(made[1]->getId(), {7, 7});
              }),
              EditResult::DONE);
    EXPECT_EQ(list.inserted, static_cast<int>(MANY));
    EXPECT_EQ(list.changed, 1);
    EXPECT_EQ(doc.getPage(2)->getWidth(), 7);
    EXPECT_EQ(layer->getElementsView().size(), 4U);
    list.unregisterListener();
    expectOneStep();
}

/// What is done to pages between two insertions stays in the order in which it was asked for
TEST_F(DocumentEditorTest, pagesAreWhereTheEditHasSeenThem) {
    std::vector<PageId> seen;
    edit([&](Transaction& t) {
        const PageId a = t.insertPage(newPage(1, stroke()), 2);
        const PageId b = t.insertPage(newPage(2, stroke()), 3);          // follows
        t.insertPages({newPage(3, stroke()), newPage(4, stroke())}, 3);  // does not
        t.insertPage(newPage(5, stroke()), 5);                           // follows
        t.movePages({a}, 0);
        t.insertPage(newPage(6, stroke()), 6);  // would follow, but for the move
        t.insertPage(newPage(7, stroke()), 99);
        t.removePages({b, pages[0]->getId()});
        t.insertPage(newPage(8, stroke()), 99);
        seen = t.getPages();
        return true;
    });
    ASSERT_EQ(doc.getPageCount(), 8U);
    for (size_t i = 0; i < seen.size(); ++i) {
        EXPECT_EQ(doc.getPage(i)->getId(), seen[i]) << i;
    }
    expectOneStep();
}

TEST_F(DocumentEditorTest, allOfThePagesOrNone) {
    const PageRef good = newPage(1, stroke());
    const auto refused = [&](Transaction& t, const std::vector<PageRef>& some) {
        return !t.insertPages(some, 0) && t.whyNot() == Refusal::NOT_POSSIBLE && t.getPages().size() == 2;
    };
    edit([&](Transaction& t) {
        EXPECT_TRUE(refused(t, {good, nullptr}));
        EXPECT_TRUE(refused(t, {good, pages[1]}));
        EXPECT_TRUE(refused(t, {good, good}));
        EXPECT_TRUE(refused(t, {good, std::make_shared<XojPage>(1, 1, true)})) << "without a layer";
        EXPECT_TRUE(t.insertPages({}, 0));
        EXPECT_TRUE(t.insertPages({good}, 99)) << "a refusal leaves no traces";
        EXPECT_TRUE(t.removePages({good->getId()}));
        EXPECT_FALSE(t.insertPages({good}, 0)) << "it is known already";
        return true;
    });
    expectNothingHappened();
}

// ---- An edit which stays open for a while

TEST_F(DocumentEditorTest, anOpenEditIsFinishedLater) {
    auto result = EditResult::NOTHING;
    auto open = editor.begin("Edit", result);
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(result, EditResult::DONE);
    open->getTransaction().change(ids[0])->setColor(RED);
    EXPECT_EQ(saved(doc), before);

    EXPECT_EQ(edit([](Transaction&) { return true; }), EditResult::NESTED);
    EXPECT_EQ(editor.begin("Another", result), nullptr);
    EXPECT_EQ(result, EditResult::NESTED);

    EXPECT_TRUE(open->getTransaction().remove(ids[1]));
    EXPECT_EQ(editor.finish(std::move(open)), EditResult::DONE);
    EXPECT_EQ(onLayer(*layer), (std::vector{ids[0], ids[2]}));
    expectOneStep();
    EXPECT_EQ(edit([](Transaction&) { return true; }), EditResult::NOTHING) << "the next one may begin";
}

TEST_F(DocumentEditorTest, anOpenEditWhichIsGivenUpHasDoneNothing) {
    auto result = EditResult::NOTHING;
    {
        const auto open = editor.begin("Edit", result);
        ASSERT_NE(open, nullptr);
        changeALot(open->getTransaction(), pages, ids, stroke(), stroke());
    }
    expectNothingHappened();
    EXPECT_EQ(edit([](Transaction&) { return true; }), EditResult::NOTHING);
}

TEST_F(DocumentEditorTest, anOpenEditDoesNotBeginOrEndAtTheWrongMoment) {
    auto result = EditResult::NOTHING;
    work.gesture = true;
    EXPECT_EQ(editor.begin("Edit", result), nullptr);
    EXPECT_EQ(result, EditResult::BUSY);
    work.gesture = false;

    // A gesture has begun meanwhile
    auto open = editor.begin("Edit", result);
    open->getTransaction().change(ids[0])->setColor(RED);
    work.gesture = true;
    EXPECT_EQ(editor.finish(std::move(open)), EditResult::BUSY);
    work.gesture = false;

    // Listeners are being told of pages
    open = editor.begin("Edit", result);
    open->getTransaction().change(ids[0])->setColor(RED);
    handler.announceTogether([&] { EXPECT_EQ(editor.finish(std::move(open)), EditResult::BUSY); });
    expectNothingHappened();
}

TEST_F(DocumentEditorTest, theDocumentIsClosedWhileAnEditIsOpen) {
    auto result = EditResult::NOTHING;
    auto open = editor.begin("Edit", result);
    open->getTransaction().change(ids[0])->setColor(RED);
    const PageRef added = newPage(1, stroke());
    EXPECT_TRUE(open->getTransaction().insertPages({added}, 0));
    doc.clear(DocumentWrite(doc));  // the lock changes its version
    EXPECT_EQ(open->getTransaction().change(ids[1]), nullptr);
    EXPECT_FALSE(open->getTransaction().insertPages({newPage(1, stroke())}, 0));
    EXPECT_EQ(open->getTransaction().whyNot(), Refusal::DOCUMENT_CHANGED);
    EXPECT_EQ(editor.finish(std::move(open)), EditResult::DOCUMENT_CHANGED);
    EXPECT_EQ(doc.getPageCount(), 0U);
    EXPECT_EQ(added->getDocument(), nullptr);
    EXPECT_FALSE(undoRedo.canUndo());
    EXPECT_EQ(events, 0);
}
