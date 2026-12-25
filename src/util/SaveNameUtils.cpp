#include "util/SaveNameUtils.h"

#include "util/PathUtil.h"  // for clearExtensions


namespace {
/// The result is a format for std::put_time: a percent sign of a name must not be read as a date placeholder
auto literal(std::u8string name) -> std::u8string {
    for (size_t pos = name.find(u8'%'); pos != std::u8string::npos; pos = name.find(u8'%', pos + 2)) {
        name.insert(pos, 1, u8'%');
    }
    return name;
}
}  // namespace

auto SaveNameUtils::parseFilenameFromWildcardString(std::u8string_view wildcardString, const fs::path& PdfPath,
                                                    const fs::path& FilePath) -> std::u8string {
    std::u8string saveString(wildcardString);
    size_t pos = saveString.find(DEFAULT_WILDCARD_START);

    // parse all wildcards until none are left
    while (pos != std::string::npos) {
        size_t wildcardStartLength = std::u8string_view(DEFAULT_WILDCARD_START).length();
        size_t endPos = saveString.find(DEFAULT_WILDCARD_END, pos + wildcardStartLength);
        if (endPos == std::u8string::npos) {
            break;
        }
        std::u8string parsedWildcard = parseWildcard(
                saveString.substr(pos + wildcardStartLength, endPos - pos - wildcardStartLength), PdfPath, FilePath);
        saveString.replace(pos, endPos + 1 - pos, parsedWildcard);
        pos += parsedWildcard.size();
        pos = saveString.find(DEFAULT_WILDCARD_START, pos);
    }

    return saveString;
}

auto SaveNameUtils::parseWildcard(std::u8string_view wildcard, const fs::path& PdfPath, const fs::path& FilePath)
        -> std::u8string {
    if (wildcard == WILDCARD_PDF_NAME) {
        fs::path path = PdfPath;
        Util::clearExtensions(path, ".pdf");
        return literal(path.u8string());
    }

    if (wildcard == WILDCARD_FILE_NAME) {
        fs::path path = FilePath;
        Util::clearExtensions(path, "");
        return literal(path.u8string());
    }

    if (wildcard == WILDCARD_DATE || wildcard == WILDCARD_TIME) {
        // Backwards compatibility: redirect to std::chrono placeholders
        return wildcard == WILDCARD_DATE ? u8"%F" : u8"%X";
    }
    // not a valid wildcard
    return u8"";
}
