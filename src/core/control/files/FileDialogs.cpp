#include "FileDialogs.h"

#include <memory>
#include <utility>

#include "gui/dialog/XojOpenDlg.h"  // for showOpenFileDialog, showAnnotatePdfDialog
#include "gui/dialog/XojSaveDlg.h"  // for SaveExportDialog
#include "util/StringUtils.h"       // for markup_escape

GtkFileDialogs::GtkFileDialogs(std::function<GtkWindow*()> parent, Settings& settings):
        parent(std::move(parent)), settings(&settings) {}

void GtkFileDialogs::ask(const std::string& question, const std::string& details,
                         const std::vector<XojMsgBox::Button>& buttons,
                         xoj::util::move_only_function<void(int)> callback, int defaultResponse) {
    XojMsgBox::askQuestion(parent(), question, details, buttons, std::move(callback), defaultResponse);
}

auto GtkFileDialogs::askUntilClosed(const std::string& question, const std::string& details,
                                    const std::vector<XojMsgBox::Button>& buttons,
                                    xoj::util::move_only_function<void(int)> callback, int defaultResponse)
        -> std::function<void()> {
    GtkWindow* dialog = XojMsgBox::askQuestionWithMarkup(parent(), StringUtils::markup_escape(question), details,
                                                         buttons, std::move(callback), defaultResponse);
    const std::shared_ptr<GWeakRef> ref(new GWeakRef, [](GWeakRef* r) {
        g_weak_ref_clear(r);
        delete r;
    });
    g_weak_ref_init(ref.get(), dialog);
    return [ref] {
        if (auto* open = static_cast<GtkWindow*>(g_weak_ref_get(ref.get()))) {
            gtk_window_destroy(open);
            g_object_unref(open);
        }
    };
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
