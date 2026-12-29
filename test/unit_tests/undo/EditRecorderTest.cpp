/*
 * Xournal++
 *
 * The recorder of changes, with a document and no window: random sequences of inserting, removing, replacing
 * and moving elements, and of inserting, removing and moving layers and pages, are undone, redone and rolled back, and
 * the document is what it was each time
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
#include "model/DocumentListener.h"
#include "model/Layer.h"
#include "model/PageBackground.h"
#include "model/PageListener.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/EditRecorder.h"
#include "util/OutputStream.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {

struct EventLog: PageListener {
    explicit EventLog(const PageRef& page) { registerToHandler(page); }
    void elementChanged(const Element* e) override { elements.push_back(e); }
    void elementsChanged(const std::vector<const Element*>& changed, const Range&) override {
        elements.insert(elements.end(), changed.begin(), changed.end());
    }
    void rangeChanged(Range&) override { ++ranges; }
    void pageChanged() override { ++pages; }
    void layerListChanged() override { ++layerLists; }
    void layerInUseChanged() override { ++layersInUse; }
    void layersLookChanged() override { ++looks; }
    std::vector<const Element*> elements;
    int ranges = 0;
    int pages = 0;
    int layerLists = 0;
    int layersInUse = 0;
    int looks = 0;
};

void addLayerTo(const PageRef& page) { page->addLayer(xoj::test::writeTo(*page), new Layer()); }

class Fixture {
public:
    explicit Fixture(unsigned seed): random(seed), doc(&handler) {
        for (int p = 0; p < 2; ++p) {
            auto page = std::make_shared<XojPage>(500, 500);
            addLayerTo(page);
            addLayerTo(page);
            doc.addPage(xoj::test::writeTo(doc), page);
            pages.push_back(page);
            for (Layer* layer: page->getLayers()) {
                for (size_t i = below(7); i > 0; --i) {
                    layer->addElement(xoj::test::writeTo(*layer), stroke());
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
                        added->addElement(xoj::test::writeTo(*added), stroke());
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
                ASSERT_TRUE(step2->undo(f.doc, nullptr));
            }
            ASSERT_EQ(f.state(), middle);
            if (step1) {
                ASSERT_TRUE(step1->undo(f.doc, nullptr));
            }
            ASSERT_EQ(f.state(), start);
            if (step1) {
                ASSERT_TRUE(step1->redo(f.doc, nullptr));
            }
            ASSERT_EQ(f.state(), middle);
            if (step2) {
                ASSERT_TRUE(step2->redo(f.doc, nullptr));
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
        step->undo(f.doc, nullptr);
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
    step->undo(f.doc, nullptr);
    EXPECT_EQ(first.pages, 0);
    EXPECT_EQ(second.pages, 1);
}

TEST(EditRecorderTest, changesWhichChangeNothingMakeNoStep) {
    Fixture f(1);
    const PageRef& page = f.pages[0];
    Layer& layer = *page->getLayers()[0];
    for (int i = 0; i < 3; ++i) {
        layer.addElement(xoj::test::writeTo(layer), f.stroke());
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
    page->setSelectedLayerId(xoj::test::writeTo(*page), 1);
    EventLog log(page);
    EditRecorder edit(f.doc);
    edit.insertLayer(page, std::make_unique<Layer>(), 1);
    edit.tell();
    EXPECT_EQ(log.layerLists, 1);
    EXPECT_EQ(log.looks, 0) << "an empty layer shows nothing";
    const auto inserted = edit.finish("Insert layer");

    Layer& full = *page->getLayers()[0];
    full.addElement(xoj::test::writeTo(full), f.stroke());
    edit.moveLayer(page, full, 2);
    edit.useLayer(page, 1);
    const auto moved = edit.finish("Move layer");
    moved->undo(f.doc, nullptr);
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

/// Two boxes and an arrow from one to the other
struct BoundArrow {
    explicit BoundArrow(Fixture& f): page(f.pages[0]), layer(*page->getLayers()[0]) {
        ShapeStyle style;
        style.width = 2;
        auto a = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0.0}, Color(0x000000U), style);
        a->setId(11);
        auto b = Shape::makeClosed(ShapeKind::Rectangle, {{300, 200}, 60, 40, 0.0}, Color(0x000000U), style);
        b->setId(12);
        box = b.get();
        auto line = Shape::makeLinear(ShapeKind::Arrow, {{100, 100}, {300, 200}}, Color(0x000000U), style);
        line->setBinding(ShapeEnd::Start, {11});
        line->setBinding(ShapeEnd::End, {12});
        arrow = line.get();
        const auto write = xoj::test::writeTo(layer);
        layer.addElement(write, std::move(a));
        layer.addElement(write, std::move(b));
        layer.addElement(write, std::move(line));
        xoj::shape::rerouteBindings(layer);
    }
    /// Another reader would find it where it belongs
    bool follows() const {
        const std::unique_ptr<Layer> copy(layer.clone());
        return !xoj::shape::rerouteBindings(*copy).isValid();
    }
    ElementPtr movedBox() const {
        auto copy = box->clone();
        copy->move(0, 150);
        return copy;
    }

    PageRef page;
    Layer& layer;
    Shape* box = nullptr;
    Shape* arrow = nullptr;
};

/// R10-1: the end of an arrow whose shape is on another layer waits where it is, and jumps when the shape comes back
TEST(EditRecorderTest, anArrowEndWhichWakesUpGoesBackWithUndo) {
    using Identity = EditRecorder::Identity;
    Fixture f(2);
    BoundArrow b(f);
    Layer& other = *b.page->getLayers()[1];
    EditRecorder edit(f.doc);
    const auto place = [](const Element* e) { return InsertionOrderRef{InsertionPositionRef(e, 0)}; };
    edit.move(b.page, b.layer, b.page, other, place(b.box));
    auto away = edit.finish("away");
    auto moved = b.movedBox();
    Element* box = moved.get();
    edit.replace(b.page, other, b.box, std::move(moved), Identity::SAME);
    auto elsewhere = edit.finish("elsewhere");
    const auto dormant = b.arrow->getPoints();

    edit.move(b.page, other, b.page, b.layer, place(box));
    auto back = edit.finish("back");
    const auto woken = b.arrow->getPoints();
    ASSERT_NE(woken, dormant) << "the end jumps to the shape";

    back->undo(f.doc, nullptr);
    EXPECT_EQ(b.arrow->getPoints(), dormant);
    back->redo(f.doc, nullptr);
    EXPECT_EQ(b.arrow->getPoints(), woken);
    back->undo(f.doc, nullptr);
    elsewhere->undo(f.doc, nullptr);
    away->undo(f.doc, nullptr);
    EXPECT_TRUE(b.follows());
}

TEST(EditRecorderTest, boundArrowsFollowUnderTheLockOfTheChange) {
    using Identity = EditRecorder::Identity;
    Fixture f(1);
    BoundArrow b(f);
    const auto before = b.arrow->getPoints();
    EventLog events(b.page);

    EditRecorder edit(f.doc);
    edit.replace(b.page, b.layer, b.box, b.movedBox(), Identity::SAME);
    EXPECT_TRUE(b.follows());
    const auto moved = b.arrow->getPoints();
    EXPECT_NE(moved, before);
    auto step = edit.finish("alone");
    EXPECT_EQ(events.ranges, 1) << "the way of the arrow is drawn again";

    step->undo(f.doc, nullptr);
    EXPECT_EQ(b.arrow->getPoints(), before);
    {
        EditRecorder::Together together(edit);
        edit.replace(b.page, b.layer, b.box, b.movedBox(), Identity::SAME);
    }
    EXPECT_EQ(b.arrow->getPoints(), moved);
    edit.rollback();
    EXPECT_TRUE(b.follows());
    EXPECT_EQ(b.arrow->getPoints(), before);

    // It is bound to nothing there now, and is as before when that is back
    const Element* box = b.box;
    edit.remove(b.page, b.layer, {&box, 1});
    EXPECT_TRUE(b.follows());
    edit.takeBack();
    EXPECT_EQ(b.arrow->getPoints(), before);
}

TEST(EditRecorderTest, boundArrowsStayWhileElementsAreOnlyTakenOff) {
    Fixture f(1);
    BoundArrow b(f);
    const auto before = b.arrow->getPoints();
    EditRecorder edit(f.doc, EditRecorder::Arrows::STAY);
    edit.replace(b.page, b.layer, b.box, b.movedBox(), EditRecorder::Identity::SAME);
    EXPECT_EQ(b.arrow->getPoints(), before);
    EXPECT_FALSE(b.follows());
    edit.rollback();
    EXPECT_EQ(b.arrow->getPoints(), before);
}

/// Follows the announcements about the list of pages, as the views do
struct PageListMirror: DocumentListener {
    explicit PageListMirror(Document& doc): doc(doc) {
        list = pages();
        registerListener(doc.getHandler());
    }
    std::vector<PageRef> pages() const {
        std::vector<PageRef> all;
        for (size_t i = 0; i < doc.getPageCount(); ++i) {
            all.push_back(doc.getPage(i));
        }
        return all;
    }
    void pageInserted(size_t number, const PageRef& page) override {
        ASSERT_LE(number, list.size());
        list.insert(list.begin() + static_cast<ptrdiff_t>(number), page);
    }
    void pageDeleted(size_t number) override {
        ASSERT_LT(number, list.size());
        list.erase(list.begin() + static_cast<ptrdiff_t>(number));
    }
    void pageMoved(size_t from, size_t to) override {
        ASSERT_LT(std::max(from, to), list.size());
        PageRef page = list[from];
        list.erase(list.begin() + static_cast<ptrdiff_t>(from));
        list.insert(list.begin() + static_cast<ptrdiff_t>(to), std::move(page));
    }
    void pageListChanged() override {
        ++listChanges;
        EXPECT_EQ(list, pages()) << "everybody knows the new numbers";
    }
    void pageSizeChanged(size_t page) override { sizes.push_back(page); }
    void pageChanged(size_t page) override { looks.push_back(page); }

    Document& doc;
    std::vector<PageRef> list;
    std::vector<size_t> sizes;
    std::vector<size_t> looks;
    int listChanges = 0;
};

class PagesFixture {
public:
    explicit PagesFixture(unsigned seed): random(seed), doc(&handler) {
        for (size_t i = 2 + below(6); i > 0; --i) {
            doc.addPage(xoj::test::writeTo(doc), newPage());
        }
    }

    size_t below(size_t n) { return std::uniform_int_distribution<size_t>(0, n - 1)(random); }
    PageRef newPage() { return std::make_shared<XojPage>(++counter, 100); }

    /// The very same objects in the same order, and what the recorder can change of them
    std::string state() const {
        std::string res;
        for (size_t i = 0; i < doc.getPageCount(); ++i) {
            const PageRef page = doc.getPage(i);
            res += std::to_string(reinterpret_cast<uintptr_t>(page.get())) + " " + std::to_string(page->getWidth()) +
                   "x" + std::to_string(page->getHeight()) + " " + page->getBackgroundType().id + " " +
                   std::to_string(page->getPdfPageNr()) + " " + std::to_string(uint32_t(page->getBackgroundColor())) +
                   "|";
        }
        return res;
    }

    std::vector<PageRef> some() {
        std::vector<PageRef> chosen;
        for (size_t i = 0; i < doc.getPageCount(); ++i) {
            if (below(3) == 0) {
                chosen.push_back(doc.getPage(i));
            }
        }
        std::shuffle(chosen.begin(), chosen.end(), random);
        return chosen;
    }

    void change(EditRecorder& edit) {
        for (size_t n = 1 + below(6); n > 0; --n) {
            const size_t count = doc.getPageCount();
            const PageRef page = doc.getPage(below(count));
            switch (below(6)) {
                case 0: {
                    std::vector<PageRef> added;
                    for (size_t i = below(4); i > 0; --i) {
                        // Also one which was in the document before
                        const bool again = !gone.empty() && below(2) == 0;
                        added.push_back(again ? gone.back() : newPage());
                        if (again) {
                            gone.pop_back();
                        }
                    }
                    const size_t number = below(count + 1);
                    edit.insertPages(added, number);
                    ASSERT_EQ(doc.getPageCount(), count + added.size());
                    for (size_t i = 0; i < added.size(); ++i) {
                        ASSERT_EQ(doc.getPage(number + i), added[i]);
                    }
                    break;
                }
                case 1: {
                    const auto removed = some();
                    if (removed.size() < count) {
                        edit.removePages(removed);
                        ASSERT_EQ(doc.getPageCount(), count - removed.size());
                        gone.insert(gone.end(), removed.begin(), removed.end());
                    }
                    break;
                }
                case 2: {
                    auto moved = some();
                    const size_t before = below(count + 1);
                    std::vector<PageRef> want, block;
                    for (size_t i = 0; i <= count; ++i) {
                        if (i == before) {
                            for (size_t k = 0; k < count; ++k) {
                                if (std::find(moved.begin(), moved.end(), doc.getPage(k)) != moved.end()) {
                                    want.push_back(doc.getPage(k));
                                }
                            }
                        }
                        if (i < count && std::find(moved.begin(), moved.end(), doc.getPage(i)) == moved.end()) {
                            want.push_back(doc.getPage(i));
                        }
                    }
                    edit.movePages(moved, before);
                    for (size_t i = 0; i < count; ++i) {
                        ASSERT_EQ(doc.getPage(i), want[i]);
                    }
                    break;
                }
                case 3:
                    edit.setPageSize(page, {++counter, 200});
                    break;
                case 4:
                    edit.setBackground(page, PageBackground::ofPdfPage(below(9)), {++counter, 300});
                    break;
                default: {
                    PageBackground paper{PageType("graph")};
                    paper.color = Color(static_cast<uint32_t>(below(0xffffff)));
                    edit.setBackground(page, paper);
                    ASSERT_EQ(page->getBackground(), paper);
                    break;
                }
            }
        }
    }

    std::mt19937 random;
    DocumentHandler handler;
    Document doc;
    std::vector<PageRef> gone;
    double counter = 0;
};

TEST(EditRecorderTest, randomSequencesOnPagesAreUndoneRedoneAndRolledBackExactly) {
    for (unsigned seed = 0; seed < 3000; ++seed) {
        SCOPED_TRACE("seed " + std::to_string(seed));
        PagesFixture f(seed);
        PageListMirror mirror(f.doc);
        const std::string start = f.state();
        EditRecorder edit(f.doc);
        f.change(edit);
        const std::string middle = f.state();
        const bool told = f.below(2) == 0;
        if (told) {
            edit.tell();
            ASSERT_EQ(mirror.list, mirror.pages());
        }
        f.change(edit);
        const std::string end = f.state();
        if (f.below(3) == 0) {
            edit.rollback();
            ASSERT_EQ(f.state(), start);
            ASSERT_EQ(mirror.list, mirror.pages());
            continue;
        }
        edit.tell();
        ASSERT_EQ(mirror.list, mirror.pages());
        const auto step = edit.finish("step");
        if (!step) {
            ASSERT_EQ(end, start);
            continue;
        }
        for (int round = 0; round < 2; ++round) {
            ASSERT_TRUE(step->undo(f.doc, nullptr));
            ASSERT_EQ(f.state(), start);
            ASSERT_EQ(mirror.list, mirror.pages());
            ASSERT_TRUE(step->redo(f.doc, nullptr));
            ASSERT_EQ(f.state(), end);
            ASSERT_EQ(mirror.list, mirror.pages());
        }
        if (::testing::Test::HasFailure()) {
            return;
        }
    }
}

TEST(EditRecorderTest, changesOfPagesWhichChangeNothingMakeNoStep) {
    PagesFixture f(1);
    PageListMirror mirror(f.doc);
    const PageRef page = f.doc.getPage(0);
    const PageRef stranger = f.newPage();
    EditRecorder edit(f.doc);
    edit.insertPages({}, 0);
    edit.removePages({});
    edit.removePages({stranger});
    edit.movePages({}, 0);
    edit.movePages({stranger}, 0);
    edit.movePages({page}, 0);
    edit.movePages({page}, 1);
    edit.movePages({f.doc.getPage(1), page}, 1);
    edit.setPageSize(page, {page->getWidth(), page->getHeight()});
    edit.setBackground(page, page->getBackground());
    edit.tell();
    EXPECT_EQ(edit.finish("nothing"), nullptr);
    EXPECT_EQ(mirror.listChanges, 0);
    EXPECT_TRUE(mirror.sizes.empty() && mirror.looks.empty());
}

TEST(EditRecorderTest, aNewPaperIsToldWithTheNumberWhichThePageHasThen) {
    PagesFixture f(1);
    PageListMirror mirror(f.doc);
    const PageRef page = f.doc.getPage(0);
    EditRecorder edit(f.doc);
    edit.setPageSize(page, {500, 500});
    edit.setBackground(page, {PageType("graph")});
    edit.insertPages({f.newPage(), f.newPage()}, 0);
    edit.tell();
    EXPECT_EQ(mirror.sizes, std::vector<size_t>{2});
    EXPECT_EQ(mirror.looks, std::vector<size_t>{2});
    const auto step = edit.finish("step");
    step->undo(f.doc, nullptr);
    EXPECT_EQ(mirror.sizes, (std::vector<size_t>{2, 0}));
    EXPECT_EQ(mirror.looks, (std::vector<size_t>{2, 0}));
}

TEST(EditRecorderTest, aNewPaperOfAPageWhichIsGoneIsToldToNobody) {
    PagesFixture f(1);
    PageListMirror mirror(f.doc);
    const PageRef page = f.newPage();
    EditRecorder edit(f.doc);
    edit.setPageSize(page, {400, 500});
    edit.tell();
    const auto step = edit.finish("step");
    EXPECT_TRUE(step->undo(f.doc, nullptr));
    EXPECT_TRUE(mirror.sizes.empty());
    ASSERT_TRUE(f.doc.try_lock());
    f.doc.unlock();
}

}  // namespace
