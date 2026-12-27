/*
 * Xournal++
 *
 * Undo action for replacing a missing PDF file
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "UndoAction.h"  // for UndoAction
#include "filesystem.h"  // for path

class Control;
class DocumentWrite;

class MissingPdfUndoAction: public UndoAction {
public:
    MissingPdfUndoAction(const fs::path& oldFilepath, bool oldAttachPdf);
    ~MissingPdfUndoAction() override;

public:
    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;

    std::string getText() override;

private:
    fs::path filepath;
    bool attachPdf;
    bool read = false;  ///< the last thing it did was to read a PDF
};
