/*
 * Xournal++
 *
 * A new color for 50 000 strokes: by an edit of the document, and by the recorder alone. Many new pages in one edit
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

#ifdef __GLIBC__
#include <malloc.h>  // for mallinfo2
#endif

#include "control/edit/DocumentEditor.h"
#include "control/edit/WorkInProgress.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/DocumentWrite.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/EditRecorder.h"
#include "undo/UndoRedoHandler.h"

#include "DocumentEdit.h"

namespace {

constexpr int STROKES = 50000;
constexpr int POINTS = 40;

struct Idle: xoj::edit::WorkInProgress {
    bool isGestureHoldingElements() const override { return false; }
    std::optional<OpenText> getOpenText() const override { return std::nullopt; }
    std::function<void()> keepSelection(const std::vector<PageRef>&) override { return {}; }
};

/// In MiB, 0 if it is not known
double allocated() {
#ifdef __GLIBC__
    const auto info = mallinfo2();
    return static_cast<double>(info.uordblks + info.hblkhd) / (1024 * 1024);
#else
    return 0;
#endif
}

class DocumentEditorBenchmark: public ::testing::Test {
protected:
    DocumentEditorBenchmark():
            doc(&handler), undoRedo(doc, nullptr), page(std::make_shared<XojPage>(1000, 1000, true)) {
        const auto write = DocumentWrite::unshared(doc);
        page->addLayer(write, new Layer());
        layer = page->getLayers()[0];
        for (int i = 0; i < STROKES; ++i) {
            auto stroke = std::make_unique<Stroke>();
            for (int p = 0; p < POINTS; ++p) {
                stroke->addPoint(Point(i % 1000, p));
            }
            stroke->setWidth(1);
            stroke->getBoundingBox();
            layer->addElement(write, std::move(stroke));
        }
        doc.addPage(write, page);
        doc.setShared();
    }

    template <class Recolor>
    void measure(const char* name, Recolor&& recolor) {
        for (int round = 0; round < 5; ++round) {
            const Color color(0xff000000U + static_cast<unsigned>(round) + 1);
            const double before = allocated();
            const auto start = std::chrono::steady_clock::now();
            recolor(color);
            const std::chrono::duration<double, std::milli> time = std::chrono::steady_clock::now() - start;
            std::printf("%-12s %7.1f ms, %6.1f MiB kept for undo\n", name, time.count(), allocated() - before);
            ASSERT_EQ(layer->getElementsView()[STROKES - 1]->getColor(), color);
            undoRedo.clearContents();
        }
    }

    DocumentHandler handler;
    Document doc;
    UndoRedoHandler undoRedo;
    PageRef page;
    Layer* layer = nullptr;
};

TEST_F(DocumentEditorBenchmark, transaction) {
    Idle idle;
    xoj::edit::DocumentEditor editor(doc, undoRedo, idle);
    measure("transaction", [&](Color color) {
        editor.edit("Change color", [&](xoj::edit::Transaction& t) {
            for (const Element* e: t.getElements(layer->getId())) {
                t.change(e->getElementId())->setColor(color);
            }
            return true;
        });
    });
}

TEST_F(DocumentEditorBenchmark, recorder) {
    measure("recorder", [&](Color color) {
        std::vector<EditRecorder::Replacement> replacements;
        replacements.reserve(STROKES);
        for (const Element* e: layer->getElementsView()) {
            auto& r = replacements.emplace_back(EditRecorder::Replacement{e, {}, EditRecorder::Identity::SAME});
            r.by.push_back(e->clone());
            r.by.back()->setColor(color);
        }
        EditRecorder edit(doc);
        edit.replace(page, *layer, std::move(replacements));
        edit.tell();
        undoRedo.addUndoAction(edit.finish("Change color"));
    });
}

/// @param insert puts the pages to the front
template <class Insert>
void measurePages(const char* name, Insert&& insert) {
    using Clock = std::chrono::steady_clock;
    const auto since = [](Clock::time_point start) {
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    };
    for (const size_t count: {size_t{500}, size_t{500}, size_t{10000}}) {
        DocumentHandler handler;
        Document doc(&handler);
        UndoRedoHandler undoRedo(doc, nullptr);
        Idle idle;
        xoj::edit::DocumentEditor editor(doc, undoRedo, idle);
        const auto make = [] {
            auto page = std::make_shared<XojPage>(500, 700, true);
            page->addLayer(xoj::test::writeTo(*page), new Layer());
            return page;
        };
        std::vector<PageRef> pages;
        for (size_t i = 0; i < count; ++i) {
            doc.addPage(DocumentWrite::unshared(doc), make());
            pages.push_back(make());
        }
        doc.setShared();
        auto start = Clock::now();
        editor.edit("Insert", [&](xoj::edit::Transaction& t) {
            insert(t, pages);
            return true;
        });
        const double inserted = since(start);
        ASSERT_EQ(doc.getPageCount(), 2 * count);
        start = Clock::now();
        undoRedo.undo();
        const double undone = since(start);
        start = Clock::now();
        undoRedo.redo();
        std::printf("%-12s %5zu pages to %5zu: %7.2f ms, undo %7.2f ms, redo %7.2f ms\n", name, count, count, inserted,
                    undone, since(start));
        ASSERT_EQ(doc.getPage(count - 1), pages.back());
    }
}

TEST(ManyPagesBenchmark, oneAfterTheOther) {
    measurePages("one by one", [](xoj::edit::Transaction& t, const std::vector<PageRef>& pages) {
        size_t number = 0;
        for (const PageRef& page: pages) {
            t.insertPage(page, number++);
        }
    });
}

TEST(ManyPagesBenchmark, together) {
    measurePages("together",
                 [](xoj::edit::Transaction& t, const std::vector<PageRef>& pages) { t.insertPages(pages, 0); });
}

}  // namespace
