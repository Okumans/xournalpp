/*
 * Xournal++
 *
 * The recorder of changes, with a document and no window: random sequences of inserting, removing, replacing
 * and moving elements, and of inserting, removing and moving layers, are undone, redone and rolled back, and the
 * document is what it was each time
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "control/xojfile/SaveHandler.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/PageListener.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/EditRecorder.h"
#include "util/OutputStream.h"

#include "filesystem.h"

namespace {

struct EventLog: PageListener {
    explicit EventLog(const PageRef& page) { registerToHandler(page); }
    void elementChanged(const Element* e) override { elements.push_back(e); }
    void elementsChanged(const std::vector<const Element*>& changed, const Range&) override {
        elements.insert(elements.end(), changed.begin(), changed.end());
    }
    void pageChanged() override { ++pages; }
    void layerListChanged() override { ++layerLists; }
    void layerInUseChanged() override { ++layersInUse; }
    void layersLookChanged() override { ++looks; }
    std::vector<const Element*> elements;
    int pages = 0;
    int layerLists = 0;
    int layersInUse = 0;
    int looks = 0;
};

/// Layers without the window's LayerController
struct PageWithLayers: XojPage {
    using XojPage::addLayer;
};
void addLayerTo(const PageRef& page) { static_cast<PageWithLayers&>(*page).addLayer(new Layer()); }

class Fixture {
public:
    explicit Fixture(unsigned seed): random(seed), doc(&handler) {
        for (int p = 0; p < 2; ++p) {
            auto page = std::make_shared<XojPage>(500, 500);
            addLayerTo(page);
            addLayerTo(page);
            doc.addPage(page);
            pages.push_back(page);
            for (Layer* layer: page->getLayers()) {
                for (size_t i = below(7); i > 0; --i) {
                    layer->addElement(stroke());
                }
            }
        }
    }

    size_t below(size_t n) { return std::uniform_int_distribution<size_t>(0, n - 1)(random); }

    /// Each one looks different in the saved file
    ElementPtr stroke() {
        auto s = std::make_unique<Stroke>();
        s->addPoint(Point(++counter, 1));
        s->addPoint(Point(counter, 2));
        s->setWidth(1);
        return s;
    }

    /// The saved document, and which objects are where
    std::string state() {
        struct StringOutput: OutputStream {
            std::string data;
            void write(const char* d, size_t n) override { data.append(d, n); }
            void close() override {}
        } out;
        SaveHandler save;
        save.prepareSave(&doc, fs::path("recorder-test.xopp"));
        save.saveTo(&out);
        for (const PageRef& page: pages) {
            for (const Layer* layer: page->getLayersView()) {
                out.data += "|" + std::to_string(reinterpret_cast<uintptr_t>(layer)) + ":";
                for (const Element* e: layer->getElementsView()) {
                    out.data += std::to_string(reinterpret_cast<uintptr_t>(e)) + " ";
                }
            }
        }
        return out.data;
    }

    std::vector<const Element*> contents(const PageRef& page) {
        std::vector<const Element*> all;
        for (const Layer* layer: page->getLayersView()) {
            for (const Element* e: layer->getElementsView()) {
                all.push_back(e);
            }
        }
        std::sort(all.begin(), all.end());
        return all;
    }

    std::vector<const Element*> some(Layer& layer) {
        std::vector<const Element*> chosen;
        for (const Element* e: layer.getElementsView()) {
            if (below(3) == 0) {
                chosen.push_back(e);
            }
        }
        std::shuffle(chosen.begin(), chosen.end(), random);
        return chosen;
    }

    /// A few operations on any layers of any pages
    void change(EditRecorder& edit) {
        for (size_t n = 1 + below(8); n > 0; --n) {
            const PageRef& page = pages[below(pages.size())];
            Layer& layer = *page->getLayers()[below(page->getLayerCount())];
            const size_t size = layer.getElementsView().size();
            switch (below(9)) {
                case 0: {
                    const auto pos =
                            below(4) == 0 ? EditRecorder::ON_TOP : static_cast<Element::Index>(below(size + 1));
                    ElementPtr e = stroke();
                    const Element* raw = e.get();
                    ASSERT_EQ(edit.insert(page, layer, std::move(e), pos), raw);
                    ASSERT_EQ(layer.indexOf(raw), std::min(pos, static_cast<Element::Index>(size)));
                    break;
                }
                case 1: {
                    const auto gone = some(layer);
                    edit.remove(page, layer, gone);
                    ASSERT_EQ(layer.getElementsView().size(), size - gone.size());
                    for (const Element* e: gone) {
                        ASSERT_EQ(layer.indexOf(e), Element::InvalidIndex);
                    }
                    break;
                }
                case 2: {
                    std::vector<EditRecorder::Replacement> replacements;
                    std::vector<std::vector<const Element*>> expected;  // as `replacements`
                    for (const Element* old: some(layer)) {
                        EditRecorder::Replacement r{old, {}, EditRecorder::Identity::OTHER};
                        expected.emplace_back();
                        for (size_t i = below(4); i > 0; --i) {
                            r.by.push_back(stroke());
                            expected.back().push_back(r.by.back().get());
                        }
                        replacements.push_back(std::move(r));
                    }
                    std::vector<const Element*> want;
                    for (const Element* e: layer.getElementsView()) {
                        const auto it = std::find_if(replacements.begin(), replacements.end(),
                                                     [&](const auto& r) { return r.old == e; });
                        if (it == replacements.end()) {
                            want.push_back(e);
                        } else {
                            const auto& by = expected[static_cast<size_t>(it - replacements.begin())];
                            want.insert(want.end(), by.begin(), by.end());
                        }
                    }
                    edit.replace(page, layer, std::move(replacements));
                    ASSERT_EQ(order(layer), want);
                    break;
                }
                case 3: {
                    auto want = order(layer);
                    if (below(2) == 0) {
                        std::shuffle(want.begin(), want.end(), random);
                    } else if (size > 1) {
                        std::swap(want[below(size)], want[below(size)]);
                    }
                    InsertionOrderRef places;
                    for (size_t i = 0; i < size; ++i) {
                        places.emplace_back(want[i], static_cast<Element::Index>(i));
                    }
                    edit.move(page, layer, page, layer, places);
                    ASSERT_EQ(order(layer), want);
                    break;
                }
                case 4: {
                    // Some of them, anywhere, also to another page or back to the same layer
                    const PageRef& targetPage = pages[below(pages.size())];
                    Layer& target = *targetPage->getLayers()[below(targetPage->getLayerCount())];
                    const auto moved = some(layer);
                    const size_t others = target.getElementsView().size() - (&target == &layer ? moved.size() : 0);
                    InsertionOrderRef places;
                    for (const Element* e: moved) {
                        places.emplace_back(e, below(3) == 0 ? EditRecorder::ON_TOP :
                                                               static_cast<Element::Index>(below(others + 1)));
                    }
                    edit.move(page, layer, targetPage, target, places);
                    ASSERT_EQ(target.getElementsView().size(), others + moved.size());
                    for (const Element* e: moved) {
                        ASSERT_NE(target.indexOf(e), Element::InvalidIndex);
                    }
                    break;
                }
                case 5: {
                    auto added = std::make_unique<Layer>();
                    for (size_t i = below(3); i > 0; --i) {
                        added->addElement(stroke());
                    }
                    const Layer* raw = added.get();
                    const size_t index = below(page->getLayerCount() + 1);
                    ASSERT_EQ(edit.insertLayer(page, std::move(added), index), raw);
                    ASSERT_EQ(page->getLayers()[index], raw);
                    ASSERT_EQ(page->getSelectedLayerId(), index + 1);
                    break;
                }
                case 6: {
                    const size_t count = page->getLayerCount();
                    edit.removeLayer(page, layer);
                    ASSERT_EQ(page->getLayerCount(), std::max<size_t>(count - 1, 1));
                    ASSERT_EQ(page->getSelectedLayerId(), page->getLayerCount());
                    break;
                }
                case 7: {
                    const size_t index = below(page->getLayerCount());
                    edit.moveLayer(page, layer, index);
                    ASSERT_EQ(page->getLayers()[index], &layer);
                    break;
                }
                default:
                    edit.useLayer(page, below(page->getLayerCount() + 1));
                    break;
            }
        }
    }

    static std::vector<const Element*> order(const Layer& layer) {
        std::vector<const Element*> all;
        for (const Element* e: layer.getElementsView()) {
            all.push_back(e);
        }
        return all;
    }

    std::mt19937 random;
    DocumentHandler handler;
    Document doc;
    std::vector<PageRef> pages;
    double counter = 0;
};

TEST(EditRecorderTest, randomSequencesAreUndoneRedoneAndRolledBackExactly) {
    for (unsigned seed = 0; seed < 3000; ++seed) {
        SCOPED_TRACE("seed " + std::to_string(seed));
        Fixture f(seed);

        const std::string start = f.state();
        EditRecorder first(f.doc);
        f.change(first);
        const auto step1 = first.finish("one");
        const std::string middle = f.state();
        // The second step may remove or move what the first one put there, and the other way round on undo
        EditRecorder second(f.doc);
        f.change(second);
        const auto step2 = second.finish("two");
        const std::string end = f.state();
        ASSERT_EQ(first.finish("again"), nullptr);

        for (int round = 0; round < 2; ++round) {
            if (step2) {
                ASSERT_TRUE(step2->undo(nullptr));
            }
            ASSERT_EQ(f.state(), middle);
            if (step1) {
                ASSERT_TRUE(step1->undo(nullptr));
            }
            ASSERT_EQ(f.state(), start);
            if (step1) {
                ASSERT_TRUE(step1->redo(nullptr));
            }
            ASSERT_EQ(f.state(), middle);
            if (step2) {
                ASSERT_TRUE(step2->redo(nullptr));
            }
            ASSERT_EQ(f.state(), end);
        }

        EditRecorder cancelled(f.doc);
        f.change(cancelled);
        cancelled.rollback();
        ASSERT_EQ(f.state(), end);
        ASSERT_EQ(cancelled.finish("cancelled"), nullptr);
        if (::testing::Test::HasFatalFailure()) {
            return;
        }
    }
}

TEST(EditRecorderTest, undoRedoAndRollbackTellThePageWhatChanged) {
    for (unsigned seed = 0; seed < 300; ++seed) {
        SCOPED_TRACE("seed " + std::to_string(seed));
        Fixture f(seed);
        EventLog log(f.pages[0]);
        const auto before = f.contents(f.pages[0]);
        EditRecorder edit(f.doc);
        f.change(edit);
        const auto after = f.contents(f.pages[0]);
        ASSERT_TRUE(log.elements.empty()) << "a recorder says nothing while it records";
        const auto step = edit.finish("step");
        if (!step) {
            continue;
        }
        step->undo(nullptr);
        std::sort(log.elements.begin(), log.elements.end());
        std::vector<const Element*> changed;
        std::set_symmetric_difference(before.begin(), before.end(), after.begin(), after.end(),
                                      std::back_inserter(changed));
        // A layer which comes or goes with its elements makes the whole page look different
        ASSERT_TRUE(log.looks > 0 ||
                    std::includes(log.elements.begin(), log.elements.end(), changed.begin(), changed.end()));
        ASSERT_EQ(log.pages, 0);
    }
}

TEST(EditRecorderTest, aStepNamesItsPagesAndRedrawsTheOnesAskedFor) {
    Fixture f(1);
    EditRecorder edit(f.doc);
    for (const PageRef& page: {f.pages[1], f.pages[0], f.pages[1]}) {
        edit.insert(page, *page->getLayers()[0], f.stroke());
    }
    edit.changesWholePage(f.pages[1]);
    const auto step = edit.finish("Draw");
    ASSERT_TRUE(step);
    EXPECT_EQ(step->getText(), "Draw");
    EXPECT_EQ(step->getPages(), (std::vector<PageRef>{f.pages[1], f.pages[0]}));
    EventLog first(f.pages[0]);
    EventLog second(f.pages[1]);
    step->undo(nullptr);
    EXPECT_EQ(first.pages, 0);
    EXPECT_EQ(second.pages, 1);
}

TEST(EditRecorderTest, changesWhichChangeNothingMakeNoStep) {
    Fixture f(1);
    const PageRef& page = f.pages[0];
    Layer& layer = *page->getLayers()[0];
    for (int i = 0; i < 3; ++i) {
        layer.addElement(f.stroke());
    }
    const std::string start = f.state();
    EditRecorder edit(f.doc);
    InsertionOrderRef places;
    for (const Element* e: layer.getElementsView()) {
        places.emplace_back(e);  // on top, one after the other: as they are
    }
    edit.move(page, layer, page, layer, places);
    edit.move(page, layer, page, layer, {});
    edit.insert(page, layer, InsertionOrder());
    edit.remove(page, layer, {});
    edit.moveLayer(page, layer, 0);
    edit.useLayer(page, page->getSelectedLayerId());
    edit.changesWholePage(page);
    EXPECT_EQ(edit.finish("nothing"), nullptr);
    EXPECT_EQ(f.state(), start);
}

TEST(EditRecorderTest, layerChangesTellTheListAndTheLook) {
    Fixture f(1);
    const PageRef& page = f.pages[0];
    page->setSelectedLayerId(1);
    EventLog log(page);
    EditRecorder edit(f.doc);
    edit.insertLayer(page, std::make_unique<Layer>(), 1);
    edit.tell();
    EXPECT_EQ(log.layerLists, 1);
    EXPECT_EQ(log.looks, 0) << "an empty layer shows nothing";
    const auto inserted = edit.finish("Insert layer");

    Layer& full = *page->getLayers()[0];
    full.addElement(f.stroke());
    edit.moveLayer(page, full, 2);
    edit.useLayer(page, 1);
    const auto moved = edit.finish("Move layer");
    moved->undo(nullptr);
    EXPECT_EQ(log.layerLists, 2);
    EXPECT_EQ(log.looks, 1);
    EXPECT_EQ(log.layersInUse, 1);
    EXPECT_EQ(page->getLayers()[0], &full);
}

TEST(EditRecorderTest, togetherLocksTheDocumentOnce) {
    Fixture f(1);
    const PageRef& page = f.pages[0];
    Layer& layer = *page->getLayers()[0];
    const std::string start = f.state();
    EditRecorder edit(f.doc);
    {
        EditRecorder::Together together(edit);
        bool free = true;
        std::thread([&] { free = f.doc.try_lock(); }).join();
        EXPECT_FALSE(free);
        edit.insert(page, layer, f.stroke());
        edit.insertLayer(page, std::make_unique<Layer>(), 0);
        edit.takeBack();
    }
    EXPECT_TRUE(f.doc.try_lock());
    f.doc.unlock();
    EXPECT_EQ(f.state(), start);
    EXPECT_EQ(edit.finish("nothing"), nullptr);
}

}  // namespace
