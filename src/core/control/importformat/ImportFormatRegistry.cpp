#include "ImportFormatRegistry.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "util/StringUtils.h"  // for char_cast, toLowerCase

namespace xoj::importing {

namespace {
constexpr size_t MAX_EXTENSION_LENGTH = 16;

bool isSmallLetterOrDigit(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }

bool isExtension(const std::string& extension) {
    return !extension.empty() && extension.size() <= MAX_EXTENSION_LENGTH &&
           std::ranges::all_of(extension, [](char c) { return isSmallLetterOrDigit(c) || c == '_' || c == '-'; });
}
}  // namespace

void ImportFormatRegistry::addBuiltin(std::shared_ptr<ImportFormat> format) {
    for (auto& extension: format->getExtensions()) {
        this->builtinExtensions.insert(std::move(extension));
    }
    this->formats.push_back(std::move(format));
}

auto ImportFormatRegistry::add(std::shared_ptr<ImportFormat> format) -> xoj::util::Registration {
    const std::string id = format->getId();
    if (id.empty()) {
        throw std::invalid_argument("A format needs an id");
    }
    if (find(id)) {
        throw std::invalid_argument("There is a format \"" + id + "\" already");
    }
    if (format->getName().empty()) {
        throw std::invalid_argument("The format \"" + id + "\" has no name");
    }
    const auto extensions = format->getExtensions();
    if (extensions.empty()) {
        throw std::invalid_argument("The format \"" + id + "\" has no extension");
    }
    for (const auto& extension: extensions) {
        if (!isExtension(extension)) {
            throw std::invalid_argument("\"" + extension +
                                        "\" is no extension: use 1 to 16 of a-z, 0-9, '_' and '-', without a dot");
        }
        if (std::ranges::count(extensions, extension) > 1) {
            throw std::invalid_argument("The format \"" + id + "\" has the extension \"" + extension + "\" twice");
        }
        if (this->builtinExtensions.contains(extension)) {
            throw std::invalid_argument("\"" + extension + "\" is a format of Xournal++");
        }
    }

    const ImportFormat* raw = format.get();
    this->formats.push_back(std::move(format));
    return xoj::util::Registration([this, alive = aliveFlag.token(), raw] {
        if (alive) {
            remove(raw);
        }
    });
}

void ImportFormatRegistry::remove(const ImportFormat* format) {
    const auto it = std::ranges::find(this->formats, format, &std::shared_ptr<ImportFormat>::get);
    if (it == this->formats.end()) {
        return;
    }
    // First out of the list: who hears of the end must not find it again
    const auto removed = std::move(*it);
    this->formats.erase(it);
    // Before it is cancelled: what it delivers then must not be taken any more
    if (this->onRemoved) {
        this->onRemoved(*removed);
    }
    removed->cancel();
}

auto ImportFormatRegistry::find(std::string_view id) const -> std::shared_ptr<ImportFormat> {
    const auto it = std::ranges::find_if(this->formats, [id](const auto& f) { return f->getId() == id; });
    return it != this->formats.end() ? *it : nullptr;
}

auto ImportFormatRegistry::findFor(const fs::path& file) const -> std::vector<std::shared_ptr<ImportFormat>> {
    const std::string extension = extensionOf(file);
    std::vector<std::shared_ptr<ImportFormat>> found;
    for (const auto& format: this->formats) {
        if (const auto known = format->getExtensions(); std::ranges::find(known, extension) != known.end()) {
            found.push_back(format);
        }
    }
    return found;
}

auto ImportFormatRegistry::getLabel(const ImportFormat& format) const -> std::string {
    const std::string name = format.getName();
    const bool isShared =
            std::ranges::count_if(this->formats, [&name](const auto& f) { return f->getName() == name; }) > 1;
    return isShared && !format.getPlugin().empty() ? name + " (" + format.getPlugin() + ")" : name;
}

auto ImportFormatRegistry::getFileTypes() const -> std::vector<ImportFileType> {
    std::vector<ImportFileType> types;
    for (const auto& format: this->formats) {
        for (auto& type: format->getFileTypes()) {
            if (type.name == format->getName()) {
                type.name = getLabel(*format);
            }
            types.push_back(std::move(type));
        }
    }
    return types;
}

auto ImportFormatRegistry::extensionOf(const fs::path& file) -> std::string {
    const auto u8 = file.extension().u8string();
    std::string extension = StringUtils::toLowerCase(std::string(char_cast(u8)));
    if (!extension.empty()) {
        extension.erase(0, 1);  // The dot
    }
    if (extension.size() > 1 && extension.ends_with('~')) {
        extension.pop_back();
    }
    return extension;
}

}  // namespace xoj::importing
