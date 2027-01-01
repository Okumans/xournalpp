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
#include <sys/stat.h>  // for stat
#include <unistd.h>    // for W_OK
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
    operations.remove = [](const fs::path& file) {
        std::error_code ec;
        fs::remove(file, ec);
        return !ec;
    };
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
    operations.identify = [](const fs::path& file) -> std::optional<FileId> {
#ifdef _WIN32
        const HANDLE handle = CreateFileW(file.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return std::nullopt;
        }
        BY_HANDLE_FILE_INFORMATION info;
        const bool read = GetFileInformationByHandle(handle, &info);
        CloseHandle(handle);
        const std::uint64_t index = read ? (std::uint64_t{info.nFileIndexHigh} << 32) | info.nFileIndexLow : 0;
        if (index == 0) {
            return std::nullopt;
        }
        return FileId{info.dwVolumeSerialNumber, index};
#else
        struct stat info{};
        if (stat(file.c_str(), &info) != 0) {
            return std::nullopt;
        }
        return FileId{static_cast<std::uint64_t>(info.st_dev), static_cast<std::uint64_t>(info.st_ino)};
#endif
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

std::string ReplacementSet::openElsewhereMessage(const fs::path& target) {
    return FS(_F("\"{1}\" is open in another program.") % Util::toDisplayName(target.filename()));
}

std::string ReplacementSet::couldNotKeep(const fs::path& target) const {
    return operations.openElsewhere(Util::followLinks(target)) ?
                   openElsewhereMessage(target) :
                   FS(_F("Could not keep a copy of \"{1}\".") % Util::toDisplayName(target));
}

auto ReplacementSet::stampOf(const fs::path& file) const -> std::optional<Stamp> {
    std::error_code ec;
    const auto time = fs::last_write_time(file, ec);
    if (ec) {
        return std::nullopt;
    }
    const auto size = fs::file_size(file, ec);
    if (ec) {
        return std::nullopt;
    }
    return Stamp{operations.identify(file), time, size};
}

bool ReplacementSet::isFile(const fs::path& file, const std::optional<Stamp>& stamp) const {
    return stamp && stamp->id && stampOf(file) == stamp;
}

std::string ReplacementSet::replaceAll() {
    // A file may have become read-only while the others were written
    for (const Entry& entry: entries) {
        if (isReadOnly(entry.target)) {
            return readOnlyMessage(entry.target);
        }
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
            const fs::path file = Util::followLinks(entries[i].target);
            std::error_code ec;
            if (!fs::exists(file, ec)) {
                continue;
            }
            entries[i].kept = keep(file);
            if (entries[i].kept.empty()) {
                return couldNotKeep(entries[i].target) + goBack(0);
            }
        }
    }

    for (size_t i = 0; i < entries.size(); ++i) {
        Entry& entry = entries[i];
        const fs::path file = Util::followLinks(entry.target);
        std::error_code ec;
        entry.existed = fs::exists(file, ec);
        // Another program may have made it since
        if (entry.existed && entry.kept.empty() && i + 1 < entries.size()) {
            entry.kept = keep(file);
            if (entry.kept.empty()) {
                return couldNotKeep(entry.target) + goBack(i);
            }
        }
        entry.before = stampOf(file);
        entry.written = stampOf(entry.temp);
        const fs::path temp = std::exchange(entry.temp, {});  // Moved or removed by replaceFile()
        std::string error = Util::replaceFile(temp, entry.target, {}, operations.rename);
        if (error.empty()) {
            // Where the file could only be copied into place, or the file system numbers a moved file anew, what is
            // there now is what was put there
            if (const auto now = stampOf(file); now && entry.written && now->size == entry.written->size) {
                entry.written = now;
            }
            continue;
        }
        // A network folder may do what it says it did not do
        if (isFile(file, entry.written)) {
            g_warning("%s was replaced, although that was reported as failed", Util::toDisplayName(file).c_str());
            continue;
        }
        if (operations.openElsewhere(file)) {
            error = openElsewhereMessage(entry.target);
        }
        // If the old file is certainly still there, this one needs nothing
        entry.uncertain = entry.existed ? !isFile(file, entry.before) : fs::exists(file, ec);
        return error + goBack(entry.uncertain ? i + 1 : i);
    }

    for (const Entry& entry: entries) {
        if (!entry.kept.empty() && !operations.remove(entry.kept)) {
            g_warning("Could not delete %s", Util::toDisplayName(entry.kept).c_str());
        }
    }
    return {};
}

bool ReplacementSet::isForeign(const Entry& entry, const fs::path& file) const {
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        return false;
    }
    const auto now = stampOf(file);
    return !(now &&
             ((entry.before && now->looksLike(*entry.before)) || (entry.written && now->looksLike(*entry.written))));
}

std::string ReplacementSet::goBack(size_t count) {
    std::vector<fs::path> stillKept;
    std::vector<fs::path> stillThere;
    std::vector<fs::path> leftovers;
    // Backwards: of two links to a file which was not there, the first made it and the second kept what that wrote
    for (size_t i = count; i-- > 0;) {
        Entry& entry = entries[i];
        const fs::path file = Util::followLinks(entry.target);
        std::error_code ec;
        if (!entry.existed && entry.kept.empty()) {
            // Only what this export put there: not what another program has made of it since
            if (fs::exists(file, ec) && (!isFile(file, entry.written) || !operations.remove(file))) {
                stillThere.push_back(file);
            }
        } else if (entry.kept.empty()) {
            // The last one, of which nothing was kept
        } else if (entry.uncertain && isForeign(entry, file)) {
            stillKept.push_back(
                    std::exchange(entry.kept, {}));  // Somebody else's file is there: it is not written over
        } else if (operations.rename(entry.kept, file)) {
            // Still there if both were names of the same content, which a rename leaves as they are
            operations.remove(entry.kept);
            entry.kept.clear();
        } else {
            stillKept.push_back(std::exchange(entry.kept, {}));  // Never removed
        }
    }
    // Of the files which were not replaced
    for (Entry& entry: entries) {
        if (!entry.kept.empty()) {
            if (!operations.remove(entry.kept)) {
                leftovers.push_back(entry.kept);
            }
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
        message += "\n" + std::string(_("These new files were not removed:")) + listOf(stillThere);
    }
    if (!leftovers.empty()) {
        message += "\n" + std::string(_("These copies could not be removed:")) + listOf(leftovers);
    }
    return message;
}

fs::path ReplacementSet::keep(const fs::path& file) const {
    // Not hidden: the user may have to find it. Never a file of this name which is not whole
    const auto freeName = [&file]() -> fs::path {
        constexpr std::string_view LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
        for (int attempt = 0; attempt < 100; ++attempt) {
            std::string suffix = ".previous-";
            for (int i = 0; i < 6; ++i) {
                suffix += LETTERS[static_cast<size_t>(g_random_int_range(0, static_cast<gint32>(LETTERS.size())))];
            }
            fs::path name = Util::siblingFile(file, "", suffix);
            std::error_code ec;
            if (!fs::exists(fs::symlink_status(name, ec))) {
                return name;
            }
        }
        return {};
    };

    fs::path name = freeName();
    if (name.empty()) {
        return {};
    }
    if (operations.hardLink(file, name)) {
        return name;
    }

    const fs::path copy = reserveSibling(file, ".", ".XXXXXX");
    if (copy.empty()) {
        return {};
    }
    std::error_code ec;
    if (fs::copy_file(file, copy, fs::copy_options::overwrite_existing, ec)) {
        std::error_code ignored;  // The content matters more than the date
        fs::last_write_time(copy, fs::last_write_time(file, ignored), ignored);
        if (operations.sync(copy)) {
            name = freeName();
            if (!name.empty()) {
                fs::rename(copy, name, ec);
                if (!ec) {
                    return name;
                }
            }
        }
    }
    fs::remove(copy, ec);
    return {};
}

}  // namespace xoj::util
