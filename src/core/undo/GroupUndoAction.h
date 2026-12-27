/*
 * Xournal++
 *
 * Undo action to group a list of undo actions of the same type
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

#include "UndoAction.h"  // for UndoAction

class Control;
class DocumentWrite;


class GroupUndoAction: public UndoAction {
public:
    explicit GroupUndoAction(std::string description = {});

public:
    void addAction(std::unique_ptr<UndoAction> action);

    /**
     * Get the affected pages
     */
    std::vector<PageRef> getPages() override;

    // Under one lock for all of them. The listeners are told when all are done
    void prepare(Control* control) override;
    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;

    std::string getText() override;

private:
    std::string description;
    std::vector<std::unique_ptr<UndoAction>> actions;
    bool takenBack = false;
};
