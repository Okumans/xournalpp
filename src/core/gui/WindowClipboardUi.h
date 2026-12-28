/*
 * Xournal++
 *
 * The clipboard commands in the main window
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "control/ClipboardUi.h"  // for ClipboardUi

class Control;

/// Asks the window each time: it may not be there yet, or any more
class WindowClipboardUi final: public ClipboardUi {
public:
    explicit WindowClipboardUi(Control& control);

    bool copyFromEditor() override;
    bool cutFromEditor() override;
    bool pasteIntoEditor() override;
    size_t currentPage() const override;
    bool isShown(size_t page) const override;
    void getPasteTarget(double& x, double& y) const override;
    double zoom100() const override;
    std::unique_ptr<EditSelection> newSelection(const PageRef& page, Layer* layer, size_t pageNo) override;
    void setSelection(std::unique_ptr<EditSelection> selection) override;
    void selectElement(const PageRef& page, Layer* layer, size_t pageNo, Element* element) override;
    void deleteSelection() override;
    void setActionEnabled(Action action, bool enabled) override;
    void showError(const std::string& message) override;

private:
    Control& control;
};
