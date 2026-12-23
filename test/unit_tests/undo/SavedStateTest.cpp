/*
 * Xournal++
 *
 * Which state of the undo history counts as saved
 *
 * @license GNU GPLv2 or later
 */

#include <memory>

#include <gtest/gtest.h>

#include "undo/EmergencySaveRestore.h"
#include "undo/UndoRedoHandler.h"

TEST(SavedState, undoingEverythingAfterTheOldestEntriesWereDroppedIsNotTheSavedState) {
    UndoRedoHandler undoRedo(nullptr);
    for (int i = 0; i < 200; ++i) {
        undoRedo.addUndoAction(std::make_unique<EmergencySaveRestore>());
    }
    while (undoRedo.canUndo()) {
        undoRedo.undo();
    }
    EXPECT_TRUE(undoRedo.isChanged()) << "the dropped actions are still in the document, and were never saved";
}

TEST(SavedState, undoingEverythingOfAStackThatNeverOverflowedIsUnchanged) {
    UndoRedoHandler undoRedo(nullptr);
    for (int i = 0; i < 100; ++i) {
        undoRedo.addUndoAction(std::make_unique<EmergencySaveRestore>());
    }
    while (undoRedo.canUndo()) {
        undoRedo.undo();
    }
    EXPECT_FALSE(undoRedo.isChanged());
    EXPECT_FALSE(undoRedo.isChangedAutosave());
}
