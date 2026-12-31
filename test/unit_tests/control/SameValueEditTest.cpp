/*
 * Xournal++
 *
 * An element which a Transaction has been given to change, and which is set to what it was, is no change: no undo step,
 * and the file is the same. For every element of allElementKinds() and every property which can be set.
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/edit/DocumentEditor.h"
#include "control/edit/Transaction.h"
#include "control/edit/WorkInProgress.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/XojPage.h"
#include "model/kinds/ElementKind.h"
#include "undo/UndoRedoHandler.h"
#include "util/OutputStream.h"

#include "AllElementKinds.h"
#include "DocumentEdit.h"
#include "TempDir.h"
#include "filesystem.h"

namespace {

struct Work: xoj::edit::WorkInProgress {
    bool isGestureHoldingElements() const override { return false; }
    std::optional<OpenText> getOpenText() const override { return std::nullopt; }
    std::function<void()> keepSelection(const std::vector<PageRef>&) override {
        return [] {};
    }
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
        save.prepareSave(&doc, fs::path("same-value.xopp"));
    }
    save.saveTo(&out);
    return out.data;
}

}  // namespace

TEST(SameValueEdit, anElementSetToWhatItWasIsNoChange) {
    // As the elements come out of a file: colors are opaque there, unlike some of allElementKinds()
    xoj::test::TempDir dir;
    {
        Document made(nullptr);
        auto page = std::make_shared<XojPage>(595.0, 842.0);
        for (auto& e: xoj::test::allElementKinds()) {
            page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(e));
        }
        made.addPage(xoj::test::writeTo(made), page);
        SaveHandler saver;
        saver.prepareSave(&made, dir / "made.xopp");
        saver.saveTo(dir / "made.xopp");
    }
    std::vector<std::string> messages;
    const auto loaded = LoadHandler(&messages).loadDocument(dir / "made.xopp");
    Document& doc = *loaded;
    const PageRef page = doc.getPage(0);
    UndoRedoHandler undoRedo(doc, nullptr);
    Work work;
    xoj::edit::DocumentEditor editor(doc, undoRedo, work);
    const std::string before = saved(doc);

    std::vector<ElementId> ids;
    for (const Element* e: page->getSelectedLayer()->getElementsView()) {
        ids.push_back(e->getElementId());
    }
    size_t set = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto result = editor.edit("Same", [&](xoj::edit::Transaction& t) {
            Element* e = t.change(ids[i]);
            EXPECT_NE(e, nullptr);
            e->move(0, 0);
            e->setLink(e->getLink());
            e->setExtras(e->getExtras());
            const auto& kind = xoj::kinds::kindOf(*e);
            for (const auto& property: kind.properties()) {
                if (property.set && (!property.applies || property.applies(*e))) {
                    set += property.set(*e, property.get(*e));
                }
            }
            return true;
        });
        EXPECT_EQ(result, xoj::edit::EditResult::NOTHING)
                << i << ": " << xoj::kinds::kindOf(*page->getSelectedLayer()->getElementsView()[i]).id();
    }
    EXPECT_GT(set, 50U) << "properties were set";
    EXPECT_FALSE(undoRedo.canUndo());
    EXPECT_EQ(saved(doc), before);

    // A change is seen, so the above can fail
    EXPECT_EQ(editor.edit("Other",
                          [&](xoj::edit::Transaction& t) {
                              t.change(ids[0])->setExtras(xoj::Extras({{"group", "g"}}));
                              return true;
                          }),
              xoj::edit::EditResult::DONE);
}
