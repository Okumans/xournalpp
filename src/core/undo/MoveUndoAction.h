/*
 * Xournal++
 *
 * Undo move action (EditSelection)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "model/ElementInsertionPosition.h"
#include "model/PageRef.h"  // for PageRef

#include "UndoAction.h"  // for UndoAction

class Control;
class DocumentWrite;
class Element;

/// Elements have been moved by a distance, on the layer they are on
class MoveUndoAction: public UndoAction {
public:
    MoveUndoAction(const PageRef& page, std::vector<Element*> elements, double dx, double dy);

public:
    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;
    std::string getText() override;

private:
    void move(double x, double y);

private:
    std::vector<Element*> elements;
    double dx;
    double dy;
};
