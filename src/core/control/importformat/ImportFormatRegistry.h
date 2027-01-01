/*
 * Xournal++
 *
 * The formats which can be opened, in the order in which the Open dialog lists them. Formats come and go at any time
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "util/Registration.h"    // for Registration
#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "ImportFormat.h"
#include "filesystem.h"  // for path

namespace xoj::importing {

class ImportFormatRegistry final {
public:
    /// A format of Xournal++: nobody else can take its extensions
    void addBuiltin(std::shared_ptr<ImportFormat> format);

    /**
     * Two formats may have the same extension: the user is asked then.
     * @return takes the format away again, and cancels what it is reading
     * @throws std::invalid_argument saying what is wrong with the id, the name or the extensions. Which letters an id
     * may have is not asked here: it may have the name of a folder in it
     */
    [[nodiscard]] xoj::util::Registration add(std::shared_ptr<ImportFormat> format);

    /// Hears of each format which was taken away, before it is cancelled: what it delivers then is of no use
    void setRemovalHandler(std::function<void(const ImportFormat&)> handler) { onRemoved = std::move(handler); }

    const std::vector<std::shared_ptr<ImportFormat>>& getFormats() const { return formats; }
    /// nullptr if there is no format with this id
    std::shared_ptr<ImportFormat> find(std::string_view id) const;
    /// Those which read a file with this name
    std::vector<std::shared_ptr<ImportFormat>> findFor(const fs::path& file) const;

    /// The name, and the plugin if another format has the same name
    std::string getLabel(const ImportFormat& format) const;
    /// Of all formats, for the Open dialog
    std::vector<ImportFileType> getFileTypes() const;

    /// As in ImportFormat::getExtensions(). That of a backup, such as "notes.xopp~", is the one of its original
    static std::string extensionOf(const fs::path& file);

private:
    void remove(const ImportFormat* format);

    std::vector<std::shared_ptr<ImportFormat>> formats;
    std::set<std::string> builtinExtensions;
    std::function<void(const ImportFormat&)> onRemoved;
    xoj::util::AliveFlag aliveFlag;
};

}  // namespace xoj::importing
