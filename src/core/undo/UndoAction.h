/*
 * Xournal++
 *
 * Abstract undo action
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr
#include <string>  // for string
#include <vector>  // for vector

#include "model/PageRef.h"  // for PageRef

class Control;
class Document;
class DocumentWrite;

class UndoAction {
public:
    UndoAction(std::string className);  // NOLINT
    virtual ~UndoAction() = default;

public:
    /// Takes the step back, or does it again, under one lock of the document: nobody sees or saves a part of it. Bound
    /// arrows follow in the same step. Then tells the listeners. Whoever holds the lock calls the parts below instead.
    /// @param control the window which shows `doc`, or null
    /// @return false if it is not possible
    bool undo(Document& doc, Control* control);
    bool redo(Document& doc, Control* control);
    /// For the document of the window
    bool undo(Control* control);
    bool redo(Control* control);

    /// What it needs to know of the window before the document changes. The document is not locked
    virtual void prepare(Control* control) {}
    /// These two change the document, and nothing else: they tell no listener and call no function of GTK.
    /// @return false if it is not possible. Then the document is as it was, and tell() tells nothing
    virtual bool takeBack(const DocumentWrite& write) = 0;
    virtual bool repeat(const DocumentWrite& write) = 0;
    /// Tells the listeners what the last takeBack() or repeat() has changed. The document is not locked
    virtual void tell(Control* control) = 0;

    virtual std::string getText() = 0;

    /**
     * Get the affected pages
     */
    virtual std::vector<PageRef> getPages();

    auto getClassName() const -> std::string const&;

private:
    bool run(bool (UndoAction::*change)(const DocumentWrite&), Document& doc, Control* control);

protected:
    // This is only for debugging / Testing purpose
    std::string className;
    PageRef page;
};

using UndoActionPtr = std::unique_ptr<UndoAction>;
