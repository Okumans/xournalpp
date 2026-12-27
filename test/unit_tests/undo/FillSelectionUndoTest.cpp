/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Undo of "Fill" on selected strokes gives each stroke the fill it had
 *
 * @license GNU GPLv2 or later
 */

#include <memory>   // for make_shared, make_unique, unique_ptr
#include <utility>  // for move

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/tools/EditSelectionContents.h"
#include "gui/GladeSearchpath.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/UndoAction.h"

#include "DocumentEdit.h"
#include "filesystem.h"

TEST(FillSelectionUndo, RestoresTheFillEveryStrokeHad) {
    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
    Control control(nullptr, &paths);
    auto page = std::make_shared<XojPage>(600.0, 800.0);

    // -1: not filled, otherwise the alpha of the fill
    for (int before: {-1, 0, 128, 255}) {
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(1.41);
        stroke->setFill(before);
        stroke->addPoint(Point(10, 10));
        stroke->addPoint(Point(60, 40));
        Stroke* ptr = stroke.get();

        EditSelectionContents contents({0, 0, 200, 200}, {0, 0, 200, 200}, page, page->getSelectedLayer(), nullptr);
        contents.setElements({{ptr, 0}});
        page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(stroke));

        auto undo = contents.setFill(before == -1 ? 100 : -1, -1, -1);
        ASSERT_TRUE(undo) << before;
        undo->undo(&control);
        EXPECT_EQ(ptr->getFill(), before);
    }
}
