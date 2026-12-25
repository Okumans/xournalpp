#include "ReplacementFile.h"

#include <utility>  // for move

#include <fcntl.h>        // for O_RDWR
#include <glib.h>         // for g_mkstemp_full
#include <glib/gstdio.h>  // for g_access, g_close

#include "util/PathUtil.h"           // for replaceFile, siblingFile
#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/i18n.h"               // for FS, _F

#ifdef _WIN32
#include <io.h>  // for W_OK
#ifndef W_OK
#define W_OK 2
#endif
#else
#include <unistd.h>  // for W_OK
#endif

namespace xoj::exporting {

ReplacementFile::ReplacementFile(fs::path targetPath): target(std::move(targetPath)) {
    std::error_code ec;
    if (const fs::path folder = target.parent_path(); !folder.empty() && !fs::is_directory(folder, ec)) {
        errorMessage = FS(_F("The folder \"{1}\" does not exist.") % Util::toDisplayName(folder));
        return;
    }
    const bool exists = fs::exists(target, ec);
    if (exists && !fs::is_regular_file(target, ec)) {
        file = target;
        return;
    }
    // A rename would replace even a read-only file
    if (exists && g_access(Util::GFilename(target).c_str(), W_OK) != 0) {
        errorMessage = FS(_F("Could not write \"{1}\": the file is read-only.") % Util::toDisplayName(target));
        return;
    }

    const auto pattern = Util::GFilename(Util::siblingFile(target, ".", ".XXXXXX"));
    std::string name = pattern.c_str() ? pattern.c_str() : "";
    // Not g_mkstemp(): a new file gets the permissions any new file gets
    const int fd = name.empty() ? -1 : g_mkstemp_full(name.data(), O_RDWR, 0666);
    if (fd == -1) {
        errorMessage = FS(_F("Could not write \"{1}\".") % Util::toDisplayName(target));
        return;
    }
    g_close(fd, nullptr);
    file = Util::fromGFilename(name.c_str());
}

ReplacementFile::ReplacementFile(ReplacementFile&& other) noexcept:
        target(std::move(other.target)), file(std::move(other.file)), errorMessage(std::move(other.errorMessage)) {
    other.file.clear();
}

ReplacementFile::~ReplacementFile() {
    if (!file.empty() && !isTarget()) {
        std::error_code ec;
        fs::remove(file, ec);
    }
}

std::string ReplacementFile::commit() {
    if (!errorMessage.empty() || isTarget()) {
        return errorMessage;
    }
    errorMessage = Util::replaceFile(file, target, {});
    file.clear();  // Moved or removed
    return errorMessage;
}

}  // namespace xoj::exporting
