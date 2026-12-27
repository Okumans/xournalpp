/*
 * Xournal++
 *
 * The style of many selected elements: changing the color of 50,000 strokes, its undo, their width, and what the style
 * bar shows for a selection of 50,000 elements
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <chrono>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

#include "control/stylebar/SelectionStyleProvider.h"
#include "control/tools/EditSelectionContents.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/XojPage.h"
#include "undo/UndoAction.h"

#include "DocumentEdit.h"
#include "KindElements.h"

namespace {

constexpr size_t COUNT = 50'000;
constexpr int ROUNDS = 9;

double milliseconds(const std::function<void()>& run) {
    const auto start = std::chrono::steady_clock::now();
    run();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

double median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

size_t bytesInUse() {
#ifdef __GLIBC__
    return mallinfo2().uordblks;
#else
    return 0;
#endif
}

struct Selected {
    explicit Selected(const std::vector<std::string>& names) {
        doc.addPage(xoj::test::writeTo(doc), page);
        std::vector<SelectedElement> all;
        for (size_t i = 0; i < COUNT; ++i) {
            auto e = xoj::test::makeElement(names[i % names.size()]);
            elements.push_back(e.get());
            all.push_back({e.get(), static_cast<Element::Index>(i)});
            page->getSelectedLayer()->addElement(xoj::test::writeTo(doc), std::move(e));
        }
        contents = std::make_unique<EditSelectionContents>(xoj::util::Rectangle<double>{0, 0, 200, 200},
                                                           xoj::util::Rectangle<double>{0, 0, 200, 200}, page,
                                                           page->getSelectedLayer(), nullptr);
        contents->setElements(all);
    }

    DocumentHandler handler;
    Document doc{&handler};
    PageRef page = std::make_shared<XojPage>(500, 500);
    std::vector<const Element*> elements;
    std::unique_ptr<EditSelectionContents> contents;
};

void measure(const char* name, Selected& s, const std::function<UndoActionPtr(int round)>& change) {
    std::vector<double> times;
    std::vector<double> undoTimes;
    size_t bytes = 0;
    for (int i = 0; i < ROUNDS; ++i) {
        UndoActionPtr step;
        const size_t before = bytesInUse();
        times.push_back(milliseconds([&] { step = change(i); }));
        bytes = bytesInUse() - before;
        undoTimes.push_back(milliseconds([&] { step->undo(s.doc, nullptr); }));
    }
    std::cout << name << ": " << median(times) << " ms, undo " << median(undoTimes) << " ms, step "
              << static_cast<double>(bytes) / 1e6 << " MB\n";
}

}  // namespace

TEST(ElementStyleBenchmark, changes) {
    Selected s({"pen"});
    measure("color of 50,000 strokes", s,
            [&](int i) { return s.contents->setColor(Color(0xff000000U + static_cast<uint32_t>(i) + 1)); });
    measure("width of 50,000 strokes", s, [&](int i) { return s.contents->setSize(3 + i, 3, 3, 3); });
}

TEST(ElementStyleBenchmark, styleBar) {
    using namespace xoj::stylebar;
    const std::vector<std::pair<const char*, std::vector<std::string>>> selections = {
            {"50,000 pen strokes", {"pen"}},
            {"50,000 boxes", {"box"}},
            {"50,000 texts", {"line"}},
            {"50,000 strokes and boxes", {"pen", "box"}},
            {"50,000 of six kinds", {"pen", "box", "text", "formula", "link", "image"}},
    };
    for (const auto& [name, names]: selections) {
        const Selected s(names);
        std::vector<double> times;
        for (int i = 0; i < ROUNDS; ++i) {
            size_t groups = 0;
            times.push_back(milliseconds([&] { groups = makeSelectionState(s.elements, {}).groups.size(); }));
            EXPECT_GE(groups, 2U);
        }
        std::cout << "style bar for " << name << ": " << median(times) << " ms\n";
    }
}
