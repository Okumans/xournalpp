/*
 * Xournal++
 *
 * Rename undo action for layer
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional
#include <string>    // for string

#include "model/PageRef.h"  // for PageRef

#include "UndoAction.h"  // for UndoAction

class Layer;
class Control;
class DocumentWrite;
class LayerController;

class LayerRenameUndoAction: public UndoAction {
public:
    /// @param oldName none if the layer had no name of its own
    LayerRenameUndoAction(LayerController* layerController, Layer* layer, const std::string& newName,
                          std::optional<std::string> oldName);
    /// Constructor for renaming a page's background (layer == nullptr).
    LayerRenameUndoAction(LayerController* layerController, PageRef page, const std::string& newName,
                          std::optional<std::string> oldName);
    ~LayerRenameUndoAction() override;

public:
    std::string getText() override;
    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;

private:
    Layer* layer = nullptr;
    LayerController* layerController;
    std::string newName;
    std::optional<std::string> oldName;
};
