#include "Toast.h"

namespace xoj::gui {

AdwToast* showToast(AdwToastOverlay* overlay, const std::string& text, unsigned seconds) {
    if (!overlay) {
        return nullptr;
    }
    AdwToast* toast = adw_toast_new("");
    adw_toast_set_use_markup(toast, false);
    adw_toast_set_title(toast, text.c_str());
    adw_toast_set_timeout(toast, seconds);
    adw_toast_overlay_add_toast(overlay, toast);
    return toast;
}

}  // namespace xoj::gui
