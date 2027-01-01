/*
 * Xournal++
 *
 * A file format a notebook can be made from
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "util/move_only_function.h"

#include "filesystem.h"  // for path

class Document;

namespace xoj::importing {

/// Files which have an entry of their own in the list of an Open dialog, and are among the "Supported files"
struct ImportFileType {
    std::string name;                     ///< Translated. Empty: only among the "Supported files"
    std::vector<std::string> extensions;  ///< Small letters, without the dot
    std::string mimetype;                 ///< If the system knows these files. Else they are found by their extensions
};

struct ImportedNotebook {
    std::unique_ptr<Document> document;
    /// Called when the document is the open one: for what the user is to be told or asked then. May be empty
    std::function<void()> opened;
};

struct ImportFailure {
    std::string words;
    bool isMarkup = false;  ///< `words` is Pango markup
};

struct ImportCancelled {};

using ImportResult = std::variant<ImportedNotebook, ImportFailure, ImportCancelled>;
using ImportDone = xoj::util::move_only_function<void(ImportResult)>;

/**
 * Reads files. It changes nothing in the open notebook: what becomes of the result is decided by the one who started
 * it. All of this happens in the UI thread.
 */
class ImportFormat {
public:
    virtual ~ImportFormat() = default;

    /// Letters, digits, '.', '_' and '-'. Each format has its own
    virtual std::string getId() const = 0;
    /// The translated name shown to the user
    virtual std::string getName() const = 0;
    /// The plugin which adds the format. Empty: Xournal++ itself
    virtual std::string getPlugin() const { return {}; }
    /// Small letters, without the dot. The extension decides which format reads a file, not its content
    virtual std::vector<std::string> getExtensions() const = 0;
    /// What the Open dialog lists. Empty: these files are only found under "All files"
    virtual std::vector<ImportFileType> getFileTypes() const { return {{getName(), getExtensions(), {}}}; }
    /// A file which is dropped on the window is put on the page. Else it is opened
    virtual bool isPutOnThePageByADrop() const { return false; }
    /// The notebook which was made from this file, if it is to be opened in its place
    virtual std::optional<fs::path> findNotebookOf(const fs::path&) const { return std::nullopt; }

    /**
     * Reads the file. `done` is called once, before this returns or later. An exception is a failure, too.
     * Not called again before `done` was called.
     */
    virtual void start(const fs::path& file, ImportDone done) = 0;
    /// Ends what start() began: `done` gets ImportCancelled before this returns. Nothing happens if nothing is going on
    virtual void cancel() {}
};

}  // namespace xoj::importing
