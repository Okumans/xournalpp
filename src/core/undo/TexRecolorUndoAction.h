/*
 * Xournal++
 *
 * Undo action that restores the rendered bytes and color of one or more TexImage elements.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "model/PageRef.h"  // for PageRef
#include "util/Color.h"     // for Color

#include "UndoAction.h"  // for UndoAction

class Control;
class DocumentWrite;
class TexImage;

class TexRecolorUndoAction: public UndoAction {
public:
    struct Entry {
        TexImage* element = nullptr;
        std::string oldBytes;
        Color oldColor = Colors::black;
        std::string newBytes;
        Color newColor = Colors::black;
    };

    TexRecolorUndoAction(const PageRef& page, std::vector<Entry> entries);
    TexRecolorUndoAction(const TexRecolorUndoAction&) = delete;
    TexRecolorUndoAction& operator=(const TexRecolorUndoAction&) = delete;
    ~TexRecolorUndoAction() override = default;

    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;

    std::vector<PageRef> getPages() override;
    std::string getText() override;

private:
    bool apply(bool useAfter);

    std::vector<Entry> entries;
};
