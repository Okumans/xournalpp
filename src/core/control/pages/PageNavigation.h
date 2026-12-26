/*
 * Xournal++
 *
 * Where the pages are shown, as far as the page commands need it
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <string>   // for string
#include <vector>   // for vector

#include "enums/Action.enum.h"  // for Action

/// The window implements it. A test replaces it, so that the page commands run without a window.
class PageNavigation {
public:
    virtual ~PageNavigation() = default;

    virtual size_t currentPage() const = 0;
    /// The pages chosen in the list of pages, as it has them: unsorted, and empty without a choice
    virtual std::vector<size_t> selectedPages() const = 0;

    /// What is selected or being typed goes back onto its page. Call before changing pages.
    virtual void endEditing() = 0;

    virtual void scrollToPage(size_t page) = 0;
    /// Makes this the current page
    virtual void selectPage(size_t page) = 0;
    /// The pages have other numbers than before
    virtual void updatePageNumbers() = 0;
    virtual void updateCursor() = 0;

    virtual void setActionEnabled(Action action, bool enabled) = 0;
    virtual void showError(const std::string& message) = 0;
};
