/*
 * Xournal++
 *
 * Follows links in the user interface
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <string>   // for string

#include "model/LinkTarget.h"  // for LinkNavigator, PageId

class Control;

/// Opens addresses, and shows pages with a way back (Alt+Left, or the button of a toast)
class LinkFollower final: public LinkNavigator {
public:
    explicit LinkFollower(Control* control);

    void openUrl(const std::string& url) override;
    void showPage(PageId page) override;
    void showPdfDestination(const LinkDestination& destination) override;

private:
    void offerWayBack(size_t pageBefore, size_t page);

    Control* control;
};
