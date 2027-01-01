#include "util/ReplacementSet.h"

#include <system_error>  // for error_code
#include <utility>       // for move, exchange

#include <fcntl.h>        // for O_RDWR
#include <glib.h>         // for g_mkstemp_full, g_warning
#include <glib/gstdio.h>  // for g_access, g_close

#include "util/PathUtil.h"           // for replaceFile, siblingFile, followLinks, syncToDisk
#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/i18n.h"               // for FS, _F, _

#ifdef _WIN32
#include <io.h>  // for W_OK
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef W_OK
#define W_OK 2
#endif
#else
#include <unistd.h>  // for W_OK
#endif

namespace {

/// A rename would replace even a read-only file
bool isReadOnly(const fs::path& file) {
    std::error_code ec;
    return fs::exists(file, ec) && g_access(Util::GFilename(file).c_str(), W_OK) != 0;
}

std::string readOnlyMessage(const fs::path& target) {
    return FS(_F("Could not write \"{1}\": the file is read-only.") % Util::toDisplayName(target));
}

/// An empty file of a new name next to `file`; empty if none can be made
fs::path reserveSibling(const fs::path& file, std::string_view prefix, std::string_view suffix) {
    const auto pattern = Util::GFilename(Util::siblingFile(file, prefix, suffix));
    std::string name = pattern.c_str() ? pattern.c_str() : "";
    // Not g_mkstemp(): a new file gets the permissions any new file gets
    const int fd = name.empty() ? -1 : g_mkstemp_full(name.data(), O_RDWR, 0666);
    if (fd == -1) {
        return {};
    }
    g_close(fd, nullptr);
    return Util::fromGFilename(name.c_str());
}

std::string listOf(const std::vector<fs::path>& files) {
    std::string list;
    for (const auto& file: files) {
        list += "\n" + Util::toDisplayName(file);
    }
    return list;
}

}  // namespace

namespace xoj::util {

auto ReplacementSet::Operations::standard() -> Operations {
    Operations operations;
    operations.rename = [](const fs::path& from, const fs::path& to) { return Util::safeRenameFile(from, to); };
    operations.hardLink = [](const fs::path& file, const fs::path& name) {
        std::error_code ec;
        fs::create_hard_link(file, name, ec);
        return !ec;
    };
    operations.sync = [](const fs::path& file) { return Util::syncToDisk(file); };
    operations.openElsewhere = []([[maybe_unused]] const fs::path& file) {
#ifdef _WIN32
        // Sharing nothing fails as long as anybody else has the file open
        const HANDLE handle =
                CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return GetLastError() == ERROR_SHARING_VIOLATION;
        }
        CloseHandle(handle);
#endif
        return false;
    };
    return operations;
}

ReplacementSet::ReplacementSet(Operations operations): operations(std::move(operations)) {}

ReplacementSet::~ReplacementSet() { discard(); }

std::string ReplacementSet::add(const fs::path& target) {
    std::error_code ec;
    if (const fs::path folder = target.parent_path(); !folder.empty() && !fs::is_directory(folder, ec)) {
        return FS(_F("The folder \"{1}\" does not exist.") % Util::toDisplayName(folder));
    }
    const bool exists = fs::exists(target, ec);
    if (exists && !fs::is_regular_file(target, ec)) {
        entries.push_back({target, target, {}});
        return {};
    }
    if (isReadOnly(target)) {
        return readOnlyMessage(target);
    }
    fs::path temp = reserveSibling(target, ".", ".XXXXXX");
    if (temp.empty()) {
        return FS(_F("Could not write \"{1}\".") % Util::toDisplayName(target));
    }
    entries.push_back({target, std::move(temp), {}});
    return {};
}

void ReplacementSet::removeLast() {
    const Entry& entry = entries.back();
    if (!entry.temp.empty() && entry.temp != entry.target) {
        std::error_code ec;
        fs::remove(entry.temp, ec);
    }
    entries.pop_back();
}

void ReplacementSet::discard() {
    while (!entries.empty()) {
        removeLast();
    }
}

std::string ReplacementSet::commit() {
    // What was written to directly needs nothing more
    std::erase_if(entries, [](const Entry& entry) { return entry.temp == entry.target; });
    std::string error = replaceAll();
    discard();
    return error;
}

std::string ReplacementSet::replaceAll() {
    // A file may have become read-only while the others were written
    for (const Entry& entry: entries) {
        if (isReadOnly(entry.target)) {
            return readOnlyMessage(entry.target);
        }
    }

    std::vector<bool> existed;
    for (const Entry& entry: entries) {
        std::error_code ec;
        existed.push_back(fs::exists(entry.target, ec));
    }

    // Before the first file is replaced, all that can take time or fill the disk is done. A single file needs none of
    // it: its replacement is one rename, which happens or not.
    if (entries.size() > 1) {
        for (const Entry& entry: entries) {
            if (!operations.sync(entry.temp)) {
                return FS(_F("Could not write \"{1}\".") % Util::toDisplayName(entry.target));
            }
        }
        // Nothing comes after the last one: it never has to go back
        for (size_t i = 0; i + 1 < entries.size(); ++i) {
            if (!existed[i]) {
                continue;
            }
            entries[i].kept = keep(Util::followLinks(entries[i].target));
            if (entries[i].kept.empty()) {
                std::string error = FS(_F("Could not keep a copy of \"{1}\". No file was changed.") %
                                       Util::toDisplayName(entries[i].target));
                goBack(0, existed);
                return error;
            }
        }
    }

    for (size_t i = 0; i < entries.size(); ++i) {
        Entry& entry = entries[i];
        const fs::path temp = std::exchange(entry.temp, {});  // Moved or removed by replaceFile()
        std::string error = Util::replaceFile(temp, entry.target, {}, operations.rename);
        if (!error.empty()) {
            if (const fs::path file = Util::followLinks(entry.target); operations.openElsewhere(file)) {
                error = FS(_F("\"{1}\" is open in another program.") % Util::toDisplayName(entry.target.filename()));
            }
            return error + goBack(i, existed);
        }
    }

    for (const Entry& entry: entries) {
        if (!entry.kept.empty()) {
            std::error_code ec;
            if (!fs::remove(entry.kept, ec)) {
                g_warning("Could not delete %s: %s", Util::toDisplayName(entry.kept).c_str(), ec.message().c_str());
            }
        }
    }
    return {};
}

std::string ReplacementSet::goBack(size_t count, const std::vector<bool>& existed) {
    std::vector<fs::path> stillKept;
    std::vector<fs::path> stillThere;
    // Backwards: two targets may be links to the same file
    for (size_t i = count; i-- > 0;) {
        const fs::path file = Util::followLinks(entries[i].target);
        std::error_code ec;
        if (!existed[i]) {
            if (!fs::remove(file, ec) && ec) {
                stillThere.push_back(file);
            }
        } else if (operations.rename(entries[i].kept, file)) {
            // Still there if both were names of the same content, which a rename leaves as they are
            fs::remove(entries[i].kept, ec);
            entries[i].kept.clear();
        } else {
            stillKept.push_back(std::exchange(entries[i].kept, {}));  // Never removed
        }
    }
    // Of the files which were not replaced
    for (Entry& entry: entries) {
        if (!entry.kept.empty()) {
            std::error_code ec;
            fs::remove(entry.kept, ec);
            entry.kept.clear();
        }
    }

    std::string message;
    if (!stillKept.empty()) {
        message += "\n" +
                   std::string(_("Some files could not be put back as they were. What they held before is kept "
                                 "in:")) +
                   listOf(stillKept);
    }
    if (!stillThere.empty()) {
        message += "\n" + std::string(_("These new files could not be removed:")) + listOf(stillThere);
    }
    return message;
}

fs::path ReplacementSet::keep(const fs::path& file) const {
    // Not hidden: the user may have to find it
    fs::path name = reserveSibling(file, "", ".previous-XXXXXX");
    if (name.empty()) {
        return {};
    }
    std::error_code ec;
    fs::remove(name, ec);
    if (operations.hardLink(file, name)) {
        return name;
    }
    // copy_file() refuses a name which is taken meanwhile
    if (fs::copy_file(file, name, ec) && operations.sync(name)) {
        return name;
    }
    if (ec != std::errc::file_exists) {
        fs::remove(name, ec);
    }
    return {};
}

}  // namespace xoj::util
