/*
 * Xournal++
 *
 * What the classes for the document's file ask and tell the user
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <gtk/gtk.h>  // for GtkWindow, GtkMessageType

#include "util/XojMsgBox.h"  // for XojMsgBox::Button
#include "util/move_only_function.h"

#include "filesystem.h"  // for path

class Settings;

namespace xoj::importing {
struct ImportFileType;
}

/// The answers come later, and may come after the one who asked is gone: he has to bind them to his AliveFlag
class FileDialogs {
public:
    virtual ~FileDialogs() = default;

    /// See XojMsgBox::askQuestion()
    virtual void ask(const std::string& question, const std::string& details,
                     const std::vector<XojMsgBox::Button>& buttons, xoj::util::move_only_function<void(int)> callback,
                     int defaultResponse = GTK_RESPONSE_NONE) = 0;
    /// As ask(), for a question which may lose its meaning before it is answered.
    /// @return closes it. If it was still open, its answer is GTK_RESPONSE_DELETE_EVENT, from the main loop
    virtual std::function<void()> askUntilClosed(const std::string& question, const std::string& details,
                                                 const std::vector<XojMsgBox::Button>& buttons,
                                                 xoj::util::move_only_function<void(int)> callback,
                                                 int defaultResponse = GTK_RESPONSE_NONE) {
        ask(question, details, buttons, std::move(callback), defaultResponse);
        return [] {};
    }
    virtual void showError(const std::string& message) = 0;
    /// `message` is Pango markup
    virtual void showMarkup(const std::string& message, GtkMessageType type) = 0;

    /// @param types what can be opened
    /// @param callback is not called if the user chooses nothing
    virtual void chooseFileToOpen(const std::vector<xoj::importing::ImportFileType>& types,
                                  std::function<void(fs::path)> callback) = 0;
    /// @param callback(path, attachPdf) is not called if the user chooses nothing
    virtual void choosePdf(std::function<void(fs::path, bool)> callback) = 0;
    /// `callback` gets nothing if the user chooses nothing
    virtual void chooseWhereToSave(fs::path suggestedPath,
                                   xoj::util::move_only_function<void(std::optional<fs::path>)> callback) = 0;
};

class GtkFileDialogs final: public FileDialogs {
public:
    /// @param parent asked each time, as the window comes later and goes earlier. May return nullptr
    GtkFileDialogs(std::function<GtkWindow*()> parent, Settings& settings);

    void ask(const std::string& question, const std::string& details, const std::vector<XojMsgBox::Button>& buttons,
             xoj::util::move_only_function<void(int)> callback, int defaultResponse = GTK_RESPONSE_NONE) override;
    std::function<void()> askUntilClosed(const std::string& question, const std::string& details,
                                         const std::vector<XojMsgBox::Button>& buttons,
                                         xoj::util::move_only_function<void(int)> callback,
                                         int defaultResponse = GTK_RESPONSE_NONE) override;
    void showError(const std::string& message) override;
    void showMarkup(const std::string& message, GtkMessageType type) override;
    void chooseFileToOpen(const std::vector<xoj::importing::ImportFileType>& types,
                          std::function<void(fs::path)> callback) override;
    void choosePdf(std::function<void(fs::path, bool)> callback) override;
    void chooseWhereToSave(fs::path suggestedPath,
                           xoj::util::move_only_function<void(std::optional<fs::path>)> callback) override;

private:
    std::function<GtkWindow*()> parent;
    Settings* settings;
};
