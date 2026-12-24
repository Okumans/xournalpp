/*
 * Xournal++
 *
 * The part of an undo step that has to do with the PDF of the document only
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "PdfEditRecord.h"  // for PdfEditRecord
#include "UndoAction.h"     // for UndoAction

class Control;

/// To add to a group before what refers to the pages of the edited PDF
class PdfEditUndoAction: public UndoAction {
public:
    PdfEditUndoAction(PdfEditRecord record, std::string text);

    bool undo(Control* control) override;
    bool redo(Control* control) override;
    std::string getText() override;

private:
    PdfEditRecord record;
    std::string text;
};
