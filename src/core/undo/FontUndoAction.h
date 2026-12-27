/*
 * Xournal++
 *
 * Undo action for font changes
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "model/PageRef.h"  // for PageRef
#include "util/Range.h"     // for Range

#include "UndoAction.h"  // for UndoAction

class FontUndoActionEntry;
class Layer;
class Text;
class XojFont;
class Control;
class DocumentWrite;

class FontUndoAction: public UndoAction {
public:
    FontUndoAction(const PageRef& page, Layer* layer);
    ~FontUndoAction() override;

public:
    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;
    std::string getText() override;

    void addStroke(Text* e, const XojFont& oldFont, const XojFont& newFont);

private:
    std::vector<FontUndoActionEntry*> data;

    Layer* layer;
    Range changed;  ///< by the last takeBack() or repeat()
};
