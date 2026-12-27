#include "UndoRedoHandler.h"

#include <algorithm>  // for find_if
#include <cinttypes>  // for PRIu64
#include <cstdint>    // for uint64_t
#include <iterator>   // for end, begin
#include <memory>     // for unique_ptr, allocator_traits<>::value_type
#include <utility>    // for move

#include <glib.h>  // for g_message

#include "control/Control.h"      // for Control
#include "model/Document.h"       // for Document
#include "model/DocumentWrite.h"  // for DocumentWrite
#include "undo/BoundArrows.h"     // for rerouteBoundArrows
#include "undo/UndoAction.h"      // for UndoActionPtr, UndoAction
#include "util/Assert.h"          // for xoj_assert
#include "util/XojMsgBox.h"       // for XojMsgBox
#include "util/i18n.h"            // for _, FS, _F

#include "config-debug.h"  // for DEBUG_UNDO_TRACE

static constexpr size_t UNDO_STACK_MAX_SIZE = 128;

template <typename PtrType>
inline void printAction(PtrType& action, size_t n = 666) {
    if (action) {
        g_message("%3zu -- %p / %s", n, std::to_address(action), action->getClassName().c_str());
    } else {
        g_message("%3zu -- (null)", n);
    }
}

auto UndoRedoHandler::UndoStack::next(iterator it) -> iterator {
    ++it;
    if (it == operations.end()) {
        it = operations.begin();
    }
    return it;
}

auto UndoRedoHandler::UndoStack::prev(iterator it) -> iterator {
    if (it == operations.begin()) {
        it = operations.end();
    }
    return std::prev(it);
}

auto UndoRedoHandler::UndoStack::prev(std::vector<Entry>::const_iterator it) const
        -> std::vector<Entry>::const_iterator {
    if (it == operations.cbegin()) {
        it = operations.cend();
    }
    return std::prev(it);
}

UndoRedoHandler::UndoStack::UndoStack():
        operations(UNDO_STACK_MAX_SIZE), start(operations.begin()), head(operations.begin()), end(operations.begin()) {}


void UndoRedoHandler::printContents() {
#ifdef DEBUG_UNDO_TRACE
    size_t n = 0;
    g_message("undoList");
    for (auto it = stack.start; it != stack.head; it = stack.next(it)) {
        printAction(it->action, ++n);
    }
    n = 0;
    g_message("redoList");
    for (auto it = stack.head; it != stack.end; it = stack.next(it)) {
        printAction(it->action, ++n);
    }
    g_message("savedUndoId = %" PRIu64, this->savedUndoId);
#endif
}

UndoRedoHandler::UndoRedoHandler(Document& doc, Control* control): doc(doc), control(control) {}

UndoRedoHandler::~UndoRedoHandler() { clearContents(); }

void UndoRedoHandler::clearContents() {
#ifdef DEBUG_UNDO_TRACE
    for (auto it = stack.start; it != stack.end; it = stack.next(it)) {
        g_message("clearContents()::Delete UndoAction: %p / %s", it->action.get(), it->action->getClassName().c_str());
    }
#endif  // DEBUG_UNDO_TRACE

    stack = UndoStack();

    // A new id, so that a state captured before this is never taken for the one of the new contents
    this->bottomUndoId = this->nextActionId++;
    this->savedUndoId = this->bottomUndoId;
    this->autosavedUndoId = this->bottomUndoId;
    this->uncommittedState.reset();
    publishState();

    printContents();
}

void UndoRedoHandler::clearRedo() {
    for (auto it = stack.head; it != stack.end; it = stack.next(it)) {
#ifdef DEBUG_UNDO_TRACE
        g_message("clearRedo()::Delete UndoAction: %p / %s", it->action.get(), it->action->getClassName().c_str());
#endif
        it->action.reset();
        it->id = 0;
    }
    stack.end = stack.head;

    printContents();
}

void UndoRedoHandler::undo() {
    if (stack.start == stack.head) {
        g_warning("UndoRedoHandler::undo() but nothing to undo");
        return;
    }

    stack.head = stack.prev(stack.head);
    xoj_assert(stack.head->action);
    auto& undoAction = *stack.head->action;

    publishTransition();
    bool undoResult = undoAction.undo(this->doc, this->control);

    if (!undoResult) {
        std::string msg = FS(_F("Could not undo \"{1}\"\n"
                                "Something went wrong… Please write a bug report…") %
                             undoAction.getText());
        XojMsgBox::showErrorToUser(control ? control->getGtkWindow() : nullptr, msg);
    }

    runPostActionHooks(undoAction.getPages());
    publishState();
    fireUpdateUndoRedoButtons(undoAction.getPages());

    printContents();
}

void UndoRedoHandler::redo() {
    if (stack.head == stack.end) {
        g_warning("UndoRedoHandler::redo() but nothing to redo");
        return;
    }

    xoj_assert(stack.head->action);
    auto& redoAction = *stack.head->action;
    stack.head = stack.next(stack.head);

    publishTransition();
    bool redoResult = redoAction.redo(this->doc, this->control);

    if (!redoResult) {
        std::string msg = FS(_F("Could not redo \"{1}\"\n"
                                "Something went wrong… Please write a bug report…") %
                             redoAction.getText());
        XojMsgBox::showErrorToUser(control ? control->getGtkWindow() : nullptr, msg);
    }

    runPostActionHooks(redoAction.getPages());
    publishState();
    fireUpdateUndoRedoButtons(redoAction.getPages());

    printContents();
}

auto UndoRedoHandler::canUndo() -> bool { return stack.head != stack.start; }

auto UndoRedoHandler::canRedo() -> bool { return stack.head != stack.end; }

/**
 * Adds an undo Action to the list, or if nullptr does nothing
 */
void UndoRedoHandler::addUndoAction(UndoActionPtr action) {
    if (!action) {
        return;
    }

    clearRedo();

    auto& a = *action;
    stack.head->action = std::move(action);
    stack.head->id = this->nextActionId++;
    stack.head = stack.next(stack.head);
    stack.end = stack.head;

    if (stack.head == stack.start) {
        // The stack is full, we drop the oldest entry to make place for next time
        stack.start = stack.next(stack.start);
#ifdef DEBUG_UNDO_TRACE
        // the stack is full, we will overwrite this entry
        g_message("addUndoAction()::Delete UndoAction: %p / %s", stack.head->action.get(),
                  stack.head->action->getClassName().c_str());
#endif  // DEBUG_UNDO_TRACE
        this->bottomUndoId = stack.head->id;
        stack.head->action.reset();
        stack.head->id = 0;
    }

    auto moved = xoj::undo::rerouteBoundArrows(DocumentWrite(this->doc), a.getPages());
    xoj::undo::tell(std::move(moved));  // without the lock
    runPostActionHooks(a.getPages());
    publishState();
    fireUpdateUndoRedoButtons(a.getPages());

    printContents();
}

auto UndoRedoHandler::performAndAdd(UndoActionPtr& action) -> bool {
    if (!action->redo(this->doc, this->control)) {
        return false;
    }
    addUndoAction(std::move(action));
    return true;
}

auto UndoRedoHandler::undoDescription() -> std::string {
    if (canUndo()) {
        UndoAction& a = *stack.prev(stack.head)->action;
        if (!a.getText().empty()) {
            std::string txt = _("Undo: ");
            txt += a.getText();
            return txt;
        }
    }
    return _("Undo");
}

auto UndoRedoHandler::redoDescription() -> std::string {
    if (canRedo()) {
        UndoAction& a = *stack.head->action;
        if (!a.getText().empty()) {
            std::string txt = _("Redo: ");
            txt += a.getText();
            return txt;
        }
    }
    return _("Redo");
}

void UndoRedoHandler::fireUpdateUndoRedoButtons(const std::vector<PageRef>& pages) {
    for (auto&& undoRedoListener: this->listener) {
        undoRedoListener->undoRedoChanged();
    }

    for (PageRef page: pages) {
        if (!page) {
            continue;
        }

        for (auto&& undoRedoListener: this->listener) {
            undoRedoListener->undoRedoPageChanged(page);
        }
    }
}

void UndoRedoHandler::addUndoRedoListener(UndoRedoListener* listener) { this->listener.emplace_back(listener); }

auto UndoRedoHandler::addPostActionListener(PostActionHook hook) -> xoj::util::Registration {
    auto owned = std::make_shared<PostActionHook>(std::move(hook));
    this->postActionHooks->push_back(owned);
    return xoj::util::Registration([weak = std::weak_ptr(this->postActionHooks), raw = owned.get()]() {
        if (auto hooks = weak.lock()) {
            std::erase_if(*hooks, [raw](const auto& h) { return h.get() == raw; });
        }
    });
}

void UndoRedoHandler::runPostActionHooks(const std::vector<PageRef>& pages) {
    // A copy: a hook may add or remove one
    for (const auto& hook: std::vector(*this->postActionHooks)) {
        (*hook)(pages);
    }
}

auto UndoRedoHandler::currentUndoActionId() const -> uint64_t {
    if (stack.head == stack.start) {
        return this->bottomUndoId;
    }
    return stack.prev(std::vector<UndoStack::Entry>::const_iterator(stack.head))->id;
}

auto UndoRedoHandler::currentState() const -> StateId { return this->uncommittedState.value_or(currentUndoActionId()); }

void UndoRedoHandler::setUncommittedChange(bool uncommitted) {
    if (!uncommitted && !this->uncommittedState) {
        return;
    }
    this->uncommittedState = uncommitted ? std::optional<StateId>(0) : std::nullopt;
    publishState();
}

auto UndoRedoHandler::isChanged() -> bool { return this->savedUndoId != currentState(); }

auto UndoRedoHandler::isChangedAutosave() -> bool { return this->autosavedUndoId != currentState(); }

void UndoRedoHandler::publishState() {
    if (this->uncommittedState) {
        this->uncommittedState = this->nextActionId++;
    }
    this->publishedState = currentState();
}

void UndoRedoHandler::publishTransition() { this->publishedState = this->nextActionId++; }

auto UndoRedoHandler::captureState() const -> StateId { return this->publishedState; }

void UndoRedoHandler::documentAutosaved(StateId state) { this->autosavedUndoId = state; }

void UndoRedoHandler::documentSaved(StateId state) { this->savedUndoId = state; }
