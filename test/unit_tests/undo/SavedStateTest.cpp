/*
 * Xournal++
 *
 * Which state of the undo history counts as saved
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "undo/EmergencySaveRestore.h"
#include "undo/UndoAction.h"
#include "undo/UndoRedoHandler.h"

namespace {
/// Captures the state halfway through undo() and redo(), as a thread that saves may do
class CapturingAction: public UndoAction {
public:
    CapturingAction(UndoRedoHandler& handler, UndoRedoHandler::StateId& captured):
            UndoAction("CapturingAction"), handler(handler), captured(captured) {}

    bool undo(Control*) override {
        captured = handler.captureState();
        return true;
    }
    bool redo(Control*) override {
        captured = handler.captureState();
        return true;
    }
    std::string getText() override { return "Capture"; }

private:
    UndoRedoHandler& handler;
    UndoRedoHandler::StateId& captured;
};
}  // namespace

TEST(SavedState, whatIsWrittenDuringUndoOrRedoIsNotASavedState) {
    UndoRedoHandler undoRedo(nullptr);
    UndoRedoHandler::StateId captured = 0;
    undoRedo.addUndoAction(std::make_unique<CapturingAction>(undoRedo, captured));

    undoRedo.undo();
    undoRedo.documentSaved(captured);
    EXPECT_TRUE(undoRedo.isChanged());
    undoRedo.redo();
    EXPECT_TRUE(undoRedo.isChanged()) << "the file may lack what was undone";

    undoRedo.documentSaved(captured);
    EXPECT_TRUE(undoRedo.isChanged());
    undoRedo.undo();
    EXPECT_TRUE(undoRedo.isChanged()) << "the file may have what was redone";

    undoRedo.documentSaved(undoRedo.captureState());
    EXPECT_FALSE(undoRedo.isChanged());
}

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

TEST(SavedState, anUncommittedChangeIsAStateOfItsOwn) {
    UndoRedoHandler undoRedo(nullptr);
    undoRedo.addUndoAction(std::make_unique<EmergencySaveRestore>());
    const auto committed = undoRedo.captureState();
    undoRedo.documentSaved(committed);
    undoRedo.documentAutosaved(committed);

    undoRedo.setUncommittedChange(true);
    EXPECT_TRUE(undoRedo.isChanged());
    EXPECT_TRUE(undoRedo.isChangedAutosave());
    undoRedo.documentAutosaved(undoRedo.captureState());
    EXPECT_FALSE(undoRedo.isChangedAutosave());
    undoRedo.setUncommittedChange(true);
    EXPECT_TRUE(undoRedo.isChangedAutosave()) << "it changed once more";

    undoRedo.documentAutosaved(undoRedo.captureState());
    undoRedo.addUndoAction(std::make_unique<EmergencySaveRestore>());
    EXPECT_TRUE(undoRedo.isChangedAutosave()) << "another change beside it";
    undoRedo.undo();

    undoRedo.setUncommittedChange(false);
    EXPECT_FALSE(undoRedo.isChanged());
    EXPECT_EQ(undoRedo.captureState(), committed);

    undoRedo.setUncommittedChange(true);
    undoRedo.clearContents();
    EXPECT_FALSE(undoRedo.isChanged()) << "another document";
}
