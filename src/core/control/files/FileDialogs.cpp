#include "FileDialogs.h"

#include <utility>

#include "gui/dialog/XojOpenDlg.h"  // for showOpenFileDialog, showAnnotatePdfDialog
#include "gui/dialog/XojSaveDlg.h"  // for SaveExportDialog

GtkFileDialogs::GtkFileDialogs(std::function<GtkWindow*()> parent, Settings& settings):
        parent(std::move(parent)), settings(&settings) {}

void GtkFileDialogs::ask(const std::string& question, const std::string& details,
                         const std::vector<XojMsgBox::Button>& buttons,
                         xoj::util::move_only_function<void(int)> callback, int defaultResponse) {
    XojMsgBox::askQuestion(parent(), question, details, buttons, std::move(callback), defaultResponse);
}

void GtkFileDialogs::showError(const std::string& message) { XojMsgBox::showErrorToUser(parent(), message); }

void GtkFileDialogs::showMarkup(const std::string& message, GtkMessageType type) {
    XojMsgBox::showMarkupMessageToUser(parent(), message, "", type);
}

void GtkFileDialogs::chooseFileToOpen(const std::vector<xoj::importing::ImportFileType>& types,
                                      std::function<void(fs::path)> callback) {
    xoj::OpenDlg::showOpenFileDialog(parent(), settings, types, std::move(callback));
}

void GtkFileDialogs::choosePdf(std::function<void(fs::path, bool)> callback) {
    xoj::OpenDlg::showAnnotatePdfDialog(parent(), settings, std::move(callback));
}

void GtkFileDialogs::chooseWhereToSave(fs::path suggestedPath,
                                       xoj::util::move_only_function<void(std::optional<fs::path>)> callback) {
    xoj::SaveExportDialog::showSaveFileDialog(parent(), settings, std::move(suggestedPath), std::move(callback));
}
