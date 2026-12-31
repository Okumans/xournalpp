/*
 * Xournal++
 *
 * Handles Undo and Redo
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>      // for atomic
#include <cstdint>     // for uint64_t
#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <optional>    // for optional
#include <string>      // for string
#include <vector>      // for vector

#include "model/PageRef.h"      // for PageRef
#include "util/CallbackList.h"  // for CallbackList
#include "util/ListenerList.h"  // for ListenerList
#include "util/Registration.h"  // for Registration

#include "UndoAction.h"  // for UndoActionPtr

class Control;
class Document;

class UndoRedoListener {
public:
    virtual void undoRedoChanged() = 0;
    virtual void undoRedoPageChanged(PageRef page) = 0;

    virtual ~UndoRedoListener() = default;
};

class UndoRedoHandler {
public:
    /// @param control the window which shows `doc`, for the messages and the listeners. May be null
    UndoRedoHandler(Document& doc, Control* control);
    virtual ~UndoRedoHandler();

    void undo();
    void redo();

    bool canUndo();
    bool canRedo();

    void addUndoAction(UndoActionPtr action);
    /// For a step which does its own change: redoes it and, if that works, records it. Otherwise it stays with the
    /// caller, which may ask it why.
    bool performAndAdd(UndoActionPtr& action);

    std::string undoDescription();
    std::string redoDescription();

    void clearContents();

    void fireUpdateUndoRedoButtons(const std::vector<PageRef>& pages);
    void addUndoRedoListener(UndoRedoListener* listener);

    using PostActionHook = std::function<void(const std::vector<PageRef>&)>;
    /**
     * The hook runs synchronously after addUndoAction(), undo() and redo(), with the pages of the step, in the order in
     * which the hooks were added, to note the change. A step may be added before the document is changed.
     */
    [[nodiscard]] xoj::util::Registration addPostActionListener(PostActionHook hook);

    /// Names a state of the document, as far as the undo history can tell them apart. No two states share one.
    using StateId = uint64_t;
    /**
     * The state the document is in now. May be called from any thread; a thread writing the document calls it while it
     * holds the document lock, and passes it to documentSaved() or documentAutosaved() once the file is written.
     */
    StateId captureState() const;

    /**
     * Whether the document counts as changed although no action tells: text which is being typed. Each call with `true`
     * says that it changed once more, and is a state of its own; with `false` the undo history alone counts again.
     */
    void setUncommittedChange(bool uncommitted);

    bool isChanged();
    bool isChangedAutosave();
    /// `state` is the one that was written, which need not be the current one any more
    void documentAutosaved(StateId state);
    void documentSaved(StateId state);

private:
    void clearRedo();
    void runPostActionHooks(const std::vector<PageRef>& pages);
    void printContents();
    uint64_t currentUndoActionId() const;
    StateId currentState() const;
    /// Makes the current state the one captureState() returns
    void publishState();
    /// While an action is undone or redone, the document may be in neither state: captureState() then returns an id
    /// that no other state has, so that what is written in between never counts as saved
    void publishTransition();

private:
    /// A circular buffer, with an extra head indicating undone operations
    struct UndoStack {
        struct Entry {
            UndoActionPtr action;
            uint64_t id = 0;
        };

        UndoStack();

    private:
        std::vector<Entry> operations;

    public:
        using iterator = decltype(operations)::iterator;

        // the undo part is [start, head), the redo part is [head, end)
        iterator start;  ///< oldest operation in the stack. Will get overriden upon overflow
        iterator head;   ///< either end or first undone operation. == next(most recent not-undone operation)
        iterator end;    ///< past the last operation (done or undone alike)

        iterator next(iterator it);  ///< next, going back to operations.begin() if end() is reached
        iterator prev(iterator it);  ///< prev, going back to std::prev(operations.end()) if at begin()
        std::vector<Entry>::const_iterator prev(std::vector<Entry>::const_iterator it) const;
    };
    UndoStack stack;

    uint64_t nextActionId = 1;
    uint64_t savedUndoId = 0;
    uint64_t autosavedUndoId = 0;
    /// The state with nothing to undo: the document as it was cleared, or after the last action that was dropped
    uint64_t bottomUndoId = 0;
    /// The state with a change that is in no action, if there is one, see setUncommittedChange()
    std::optional<StateId> uncommittedState;
    std::atomic<StateId> publishedState = 0;

    /// Both may get more while they are told something, see ListenerList
    xoj::util::ListenerList<UndoRedoListener> listeners;
    /// Shared with the registrations, which may outlive the handler
    xoj::util::CallbackList<const std::vector<PageRef>&> postActionHooks;

    Document& doc;
    Control* control;
};
