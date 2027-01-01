/*
 * Xournal++
 *
 * 500 pages which come into the open notebook with one edit: what the canvas, the sidebar, the list of the layers and
 * an autosave see of it, with undo and redo
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/edit/DocumentEditor.h"
#include "control/edit/Transaction.h"
#include "control/files/Autosave.h"
#include "control/layer/LayerCtrlListener.h"
#include "control/xojfile/LoadHandler.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"

#include "SidebarGtkFixture.h"
#include "SpeedLimit.h"
#include "TempDir.h"

namespace {
using namespace xoj::sidebar_test;
using namespace xoj::edit;

constexpr size_t MANY = 500;

/// The current page as the list of the layers knows it
struct LayerLog: LayerCtrlListener {
    explicit LayerLog(LayerController& layers): layers(layers) { registerListener(&layers); }
    ~LayerLog() override { unregisterListener(); }
    void rebuildLayerMenu() override { look(); }
    void layerVisibilityChanged() override { look(); }
    void updateSelectedLayer() override { look(); }
    void look() {
        ++told;
        EXPECT_NE(layers.getCurrentPage(), nullptr);
    }
    LayerController& layers;
    int told = 0;
};

class ManyPagesInOneStepGtk: public SidebarGtkFixture {
protected:
    static auto newPages() -> std::vector<PageRef> {
        std::vector<PageRef> made;
        for (size_t i = 0; i < MANY; ++i) {
            auto page = std::make_shared<XojPage>(300, 400, true);
            page->addLayer(xoj::test::writeTo(*page), new Layer());
            made.push_back(std::move(page));
        }
        return made;
    }
    /// After the first page
    EditResult insert(const std::vector<PageRef>& made) {
        return control->getDocumentEditor().edit("Insert pages", [&](Transaction& t) {
            size_t number = 1;
            for (const PageRef& page: made) {
                EXPECT_NE(t.insertPage(page, number++), PageId::NONE);
            }
            return true;
        });
    }

    template <class Run>
    void measured(const char* what, Run&& run) {
        const auto start = std::chrono::steady_clock::now();
        run();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::cout << "MEASURE " << what << " " << MANY << " pages: " << ms << " ms\n";
        if (xoj::test::SPEED_LIMITS) {
            EXPECT_LT(ms, 10000) << what;
        }
    }

    void expectAllShow(size_t count, const PageRef& current) {
        runMainLoop();
        const Document& doc = *control->getDocument();
        ASSERT_EQ(doc.getPageCount(), count);
        const auto& views = window->getXournal()->getViewPages();
        ASSERT_EQ(views.size(), count);
        for (size_t i = 0; i < count; ++i) {
            ASSERT_EQ(views[i]->getPage(), doc.getPage(i)) << i;
        }
        EXPECT_EQ(control->getCurrentPage(), current);
        EXPECT_EQ(layers()->getCurrentPage(), current);
        // The cards of the sidebar around the current page
        const int number = static_cast<int>(control->getCurrentPageNo());
        EXPECT_TRUE(waitFor([&] {
            GtkWidget* c = card(number);
            return c && gtk_widget_has_css_class(cardBox(c), "is-current");
        }));
    }
};

TEST_F(ManyPagesInOneStepGtk, canvasSidebarAndLayersFollow) {
    makePages(3);
    control->getUndoRedoHandler()->clearContents();
    const PageRef first = control->getDocument()->getPage(0);
    LayerLog log(*layers());
    const auto made = newPages();

    measured("insert", [&] { EXPECT_EQ(insert(made), EditResult::DONE); });
    expectAllShow(3 + MANY, first);
    EXPECT_EQ(control->getDocument()->getPage(1), made.front());
    EXPECT_EQ(control->getDocument()->getPage(MANY), made.back());
    EXPECT_LT(log.told, 10) << "the page whose layers are listed is the same one";

    measured("undo", [&] { control->getUndoRedoHandler()->undo(); });
    expectAllShow(3, first);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo()) << "one step";

    // Redo shows what came back
    measured("redo", [&] { control->getUndoRedoHandler()->redo(); });
    runMainLoop();
    expectAllShow(3 + MANY, control->getCurrentPage());
}

TEST_F(ManyPagesInOneStepGtk, anAutosaveHasAllOfThemOrNone) {
    const xoj::test::TempDir dir;
    const fs::path copy = dir / ".doc.autosave.xopp";
    control->getDocument()->setFilepath(dir / "doc.xopp");
    const auto pagesInCopy = [&] {
        LoadHandler loader;
        const auto read = loader.loadDocument(copy);
        return read ? read->getPageCount() : 0;
    };
    Autosave& autosave = control->getAutosave();

    // One which was asked for in the edit has nothing of it
    EXPECT_EQ(control->getDocumentEditor().edit("Insert pages",
                                                [&](Transaction& t) {
                                                    size_t number = 1;
                                                    for (const PageRef& page: newPages()) {
                                                        t.insertPage(page, number++);
                                                    }
                                                    EXPECT_FALSE(control->getUndoRedoHandler()->isChangedAutosave());
                                                    return true;
                                                }),
              EditResult::DONE);
    EXPECT_TRUE(control->getUndoRedoHandler()->isChangedAutosave()) << "there is something to save";
    autosave.autosaveDue();
    ASSERT_TRUE(waitFor([&] { return fs::exists(copy); }));
    EXPECT_EQ(pagesInCopy(), 1 + MANY);
}

}  // namespace
