/*
 * Xournal++
 *
 * The window as the page commands see it: the canvas, the list of pages and the actions
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <string>   // for string
#include <vector>   // for vector

#include "control/pages/PageNavigation.h"  // for PageNavigation

class Control;

/// Asks the window each time: it may not be there yet, or any more
class WindowPageNavigation final: public PageNavigation {
public:
    explicit WindowPageNavigation(Control& control);

    size_t currentPage() const override;
    std::vector<size_t> selectedPages() const override;
    void finishInput() override;
    void endSelection() override;
    void scrollToPage(size_t page) override;
    void selectPage(size_t page) override;
    void updatePageNumbers() override;
    void updateCursor() override;
    void showPageType(const PageType& type) override;
    void setActionEnabled(Action action, bool enabled) override;
    void showError(const std::string& message) override;

private:
    Control& control;
};
