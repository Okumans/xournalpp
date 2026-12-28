/*
 * Xournal++
 *
 * What the clipboard commands need of the window
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <memory>   // for unique_ptr
#include <string>   // for string
#include <utility>  // for pair

#include "enums/Action.enum.h"  // for Action
#include "model/PageRef.h"              // for PageRef

class EditSelection;
class Element;
class Layer;

/// The window implements it. A test may replace it. Without a window, or without a view of the page, it says so
class ClipboardUi {
public:
    virtual ~ClipboardUi() = default;

    /// What is being typed takes the command for its own words. @return false if nothing is
    virtual bool copyFromEditor() = 0;
    virtual bool cutFromEditor() = 0;
    virtual bool pasteIntoEditor() = 0;

    virtual size_t currentPage() const = 0;
    /// Whether the page is shown, so that something can be selected on it
    virtual bool isShown(size_t page) const = 0;
    /// Where what is pasted goes: the middle of what is seen of the current page. Left as it is without that
    virtual void getPasteTarget(double& x, double& y) const = 0;
    virtual double zoom100() const = 0;

    /// An empty selection of the layer, to be filled with elements. Null if the page is not shown
    virtual std::unique_ptr<EditSelection> newSelection(const PageRef& page, Layer* layer, size_t pageNo) = 0;
    virtual void setSelection(std::unique_ptr<EditSelection> selection) = 0;
    /// Selects this element of the layer
    virtual void selectElement(const PageRef& page, Layer* layer, size_t pageNo, Element* element) = 0;
    virtual void deleteSelection() = 0;

    virtual void setActionEnabled(Action action, bool enabled) = 0;
    virtual void showError(const std::string& message) = 0;
};
