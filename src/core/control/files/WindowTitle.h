/*
 * Xournal++
 *
 * The title of the window: name and folder of the document, whether it has unsaved changes, and the page
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <functional>
#include <string>

class Document;
class Settings;
class UndoRedoHandler;

class WindowTitle final {
public:
    struct Host {
        std::function<bool()> hasWindow;
        std::function<size_t()> currentPage;
        /// `title` is the one the desktop shows, the other two are those of the header bar
        std::function<void(const std::string& title, const std::string& headerTitle, const std::string& headerSubtitle)>
                show;
    };

    WindowTitle(Document& doc, UndoRedoHandler& undoRedo, const Settings& settings, Host host);

    void update();

private:
    Document* doc;
    UndoRedoHandler* undoRedo;
    const Settings* settings;
    Host host;
};
