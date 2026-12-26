/*
 * Xournal++
 *
 * The recorder of changes, with a document and no window: random sequences of inserting, removing, replacing and
 * reordering are undone, redone and rolled back, and the document is what it was each time
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <memory>
#include <random>
#include <string>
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
    void pageChanged() override { ++pages; }
    std::vector<const Element*> elements;
    int pages = 0;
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
                out.data += "|";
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
            switch (below(4)) {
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
                        EditRecorder::Replacement r{old, {}};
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
                default: {
                    auto want = order(layer);
                    if (below(2) == 0) {
                        std::shuffle(want.begin(), want.end(), random);
                    } else if (size > 1) {
                        std::swap(want[below(size)], want[below(size)]);
                    }
                    edit.reorder(page, layer, want);
                    ASSERT_EQ(order(layer), want);
                    break;
                }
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
        ASSERT_TRUE(std::includes(log.elements.begin(), log.elements.end(), changed.begin(), changed.end()));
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

}  // namespace
