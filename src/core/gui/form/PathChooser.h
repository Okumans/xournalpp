/*
 * Xournal++
 *
 * Forms: the window in which a file or a folder is chosen
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <string>      // for string
#include <vector>      // for vector

#include <gtk/gtk.h>  // for GtkWindow

#include "filesystem.h"  // for path

namespace xoj::form {

enum class PathMode { OPEN, SAVE, FOLDER };

/// Asks for one path at a time. The window closes with this object
class PathChooser final {
public:
    PathChooser() = default;
    ~PathChooser() { close(); }
    PathChooser(const PathChooser&) = delete;
    PathChooser& operator=(const PathChooser&) = delete;

    struct Question {
        PathMode mode = PathMode::OPEN;
        std::string title;
        std::vector<std::string> patterns;  ///< Such as "*.png". There is "All files" too
        fs::path current;                   ///< May be empty
    };
    /// Does nothing while it asks already. @param answer gets an empty path for what is not on this computer
    void ask(GtkWindow* parent, const Question& question, std::function<void(fs::path)> answer);
    void close();
    /// Whether the window is open
    bool isAsking() const;

private:
    struct Asking;
    std::shared_ptr<Asking> asking;
};

}  // namespace xoj::form
