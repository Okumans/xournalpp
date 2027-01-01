#include "WindowTitle.h"

#include <cstring>  // for strlen
#include <string>   // for string
#include <utility>  // for move

#include <glib.h>  // for g_get_home_dir

#include "control/settings/Settings.h"  // for Settings
#include "model/Document.h"             // for Document
#include "undo/UndoRedoHandler.h"       // for UndoRedoHandler
#include "util/PathUtil.h"              // for toDisplayName
#include "util/i18n.h"                  // for _

#include "filesystem.h"  // for path

WindowTitle::WindowTitle(Document& doc, UndoRedoHandler& undoRedo, const Settings& settings, Host host):
        doc(&doc), undoRedo(&undoRedo), settings(&settings), host(std::move(host)) {}

void WindowTitle::update() {
    if (!this->host.hasWindow()) {
        return;
    }
    std::string title{};  ///< Actually a UTF-8 string
    std::string headerTitle{};
    std::string headerSubtitle{};

    this->doc->lock_shared();
    const fs::path& refPath = doc->getFilepath().empty() ? doc->getPdfFilepath() : doc->getFilepath();
    const fs::path madeFrom = doc->getMadeFrom();
    if (refPath.empty() && madeFrom.empty()) {
        title = _("Unsaved Document");
    } else if (refPath.empty()) {
        // It has the name of what it was made from, without the extension: there is no such file yet
        headerTitle = Util::toDisplayName(madeFrom.stem()) + " (" + _("Not saved yet") + ")";
        title = (undoRedo->isChanged() ? "*" : "") + headerTitle;
    } else {
        if (settings->isPageNumberInTitlebarShown()) {
            title = "[" + std::to_string(host.currentPage() + 1) + "/" + std::to_string(doc->getPageCount()) + "]  ";
        }
        if (undoRedo->isChanged()) {
            title += "*";
        }

        const std::string filename = Util::toDisplayName(refPath.filename());
        std::string folder = Util::toDisplayName(refPath.parent_path());
        if (settings->isFilepathInTitlebarShown()) {
            title += "[" + folder + "] - ";
        }
        title += filename;

        headerTitle = filename;
        if (const char* home = g_get_home_dir(); home && folder.rfind(home, 0) == 0) {
            folder = "~" + folder.substr(strlen(home));
        }
        headerSubtitle = folder;
    }
    const bool changed = undoRedo->isChanged();
    this->doc->unlock_shared();

    if (headerTitle.empty()) {
        headerTitle = _("Unsaved Document");
    }
    if (changed) {
        headerTitle = "• " + headerTitle;
    }

    title += " - Xournal++";

    host.show(title, headerTitle, headerSubtitle);
}
