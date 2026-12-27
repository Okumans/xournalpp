#include "WindowPaperQuestions.h"

#include <utility>  // for move

#include "control/Control.h"                             // for Control
#include "gui/dialog/backgroundSelect/ImagesDialog.h"    // for ImagesDialog
#include "gui/dialog/backgroundSelect/PdfPagesDialog.h"  // for PdfPagesDialog
#include "model/BackgroundImage.h"                       // for BackgroundImage
#include "util/PopupWindowWrapper.h"                     // for PopupWindowWrapper

WindowPaperQuestions::WindowPaperQuestions(Control& control): control(control) {}

void WindowPaperQuestions::choosePicture(std::function<void(BackgroundImage)> callback) {
    xoj::popup::PopupWindowWrapper<ImagesDialog> dlg(control.getGladeSearchPath(), control.getDocument(),
                                                     control.getSettings(), std::move(callback));
    dlg.show(control.getGtkWindow());
}

void WindowPaperQuestions::choosePdfPage(std::function<void(size_t)> callback) {
    xoj::popup::PopupWindowWrapper<PdfPagesDialog> dlg(control.getGladeSearchPath(), control.getDocument(),
                                                       control.getSettings(), std::move(callback));
    dlg.show(control.getGtkWindow());
}
