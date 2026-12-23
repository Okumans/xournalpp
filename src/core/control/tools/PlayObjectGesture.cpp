#include "PlayObjectGesture.h"

#include "control/Control.h"               // for Control
#include "gui/PageViewFindObjectHelper.h"  // for PlayObject
#include "gui/inputdevices/PositionInputData.h"
#include "model/Document.h"  // for Document
#include "util/XojMsgBox.h"  // for XojMsgBox
#include "util/i18n.h"       // for _F, FS

void PlayObjectGesture::onButtonPressEvent(const PositionInputData& pos, double zoom) {
    PlayObject play(&view);
    play.at(pos.x / zoom, pos.y / zoom);
    if (play.playbackStatus && !play.playbackStatus->success) {
        std::string message = FS(_F("Unable to play audio recording {1}") % play.playbackStatus->filename.u8string());
        XojMsgBox::showErrorToUser(control->getGtkWindow(), message);
    }
}
