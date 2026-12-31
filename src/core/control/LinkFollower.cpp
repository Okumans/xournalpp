#include "LinkFollower.h"

#include <cstdint>       // for int64_t
#include <optional>      // for optional
#include <shared_mutex>  // for shared_lock

#include <adwaita.h>  // for adw_toast_new, ...

#include "control/Control.h"         // for Control
#include "control/ScrollHandler.h"   // for ScrollHandler
#include "enums/Action.enum.h"       // for Action, Action_toString
#include "gui/MainWindow.h"          // for MainWindow
#include "gui/Toast.h"               // for showToast
#include "model/Document.h"          // for Document
#include "model/LinkDestination.h"   // for LinkDestination
#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/Util.h"               // for npos
#include "util/XojMsgBox.h"          // for XojMsgBox
#include "util/i18n.h"               // for FS, _, _F

LinkFollower::LinkFollower(Control* control): control(control) {}

void LinkFollower::openUrl(const std::string& url) {
    // Asks first, unless it is a web or mail address
    XojMsgBox::openURL(this->control->getGtkWindow(), url.c_str());
}

void LinkFollower::showPage(PageId page) {
    std::optional<size_t> number;
    {
        Document* doc = this->control->getDocument();
        std::shared_lock lock(*doc);
        number = doc->numberOf(page);
    }
    const size_t before = this->control->getCurrentPageNo();
    if (!number || *number == before) {
        return;
    }
    this->control->getScrollHandler()->jumpToPage(*number);
    offerWayBack(before, *number);
}

void LinkFollower::showPdfDestination(const LinkDestination& destination) {
    const size_t pdfPage = destination.getPdfPage();
    if (pdfPage == npos) {
        return;
    }
    const size_t before = this->control->getCurrentPageNo();
    this->control->getScrollHandler()->scrollToLinkDest(destination);  // offers to insert a page that is missing
    Document* doc = this->control->getDocument();
    std::shared_lock lock(*doc);
    const auto number = doc->numberOfPdfPage(pdfPage);
    lock.unlock();
    if (number) {
        offerWayBack(before, *number);
    }
}

void LinkFollower::offerWayBack(size_t pageBefore, size_t page) {
    MainWindow* win = this->control->getWindow();
    if (!win || !win->getToastOverlay() || page == pageBefore) {
        return;
    }
    const xoj::gui::Toast toast =
            xoj::gui::showToast(win->getToastOverlay(), FS(_F("Page {1}") % static_cast<int64_t>(page + 1)), 4);
    adw_toast_set_button_label(toast.get(), _("Back"));
    adw_toast_set_action_name(toast.get(), (std::string("win.") + Action_toString(Action::NAVIGATE_BACK)).c_str());
}
