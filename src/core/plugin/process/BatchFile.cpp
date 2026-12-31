#include "BatchFile.h"

#include <algorithm>    // for transform
#include <string_view>  // for string_view

#include <glib.h>  // for g_getenv, g_ascii_tolower, G_SEARCHPATH_SEPARATOR

#include "util/PathUtil.h"  // for fromGFilename

namespace {

bool isBatchName(std::string name) {
    // Windows leaves out dots and spaces at the end of a name
    while (!name.empty() && (name.back() == '.' || name.back() == ' ')) {
        name.pop_back();
    }
    std::transform(name.begin(), name.end(), name.begin(), g_ascii_tolower);
    return name.ends_with(".bat") || name.ends_with(".cmd");
}

/// Whether the file which would be run is one
bool isBatchFile(const std::string& program, const fs::path& folder, const std::string& searchPath,
                 const std::function<bool(const fs::path&)>& exists) {
    if (isBatchName(program)) {
        return true;
    }
    std::vector<fs::path> folders = {folder};
    if (program.find_first_of("/\\") == std::string::npos) {
        for (size_t begin = 0; begin <= searchPath.size();) {
            const size_t end = std::min(searchPath.find(G_SEARCHPATH_SEPARATOR, begin), searchPath.size());
            if (end > begin) {
                folders.push_back(Util::fromGFilename(searchPath.substr(begin, end - begin).c_str()));
            }
            begin = end + 1;
        }
    }
    for (const fs::path& in: folders) {
        for (const char* ending: {"", ".com", ".exe", ".bat", ".cmd"}) {
            if (exists(in / Util::fromGFilename((program + ending).c_str()))) {
                return isBatchName(program + ending);
            }
        }
    }
    return false;
}

}  // namespace

std::optional<std::string> batchFileProblem(const std::vector<std::string>& argv, const fs::path& folder,
                                            const std::string& searchPath,
                                            const std::function<bool(const fs::path&)>& exists) {
    for (size_t i = 1; i < argv.size(); ++i) {
        // Looked for only when it matters
        if (argv[i].find_first_of("\"%!^&|<>()\r\n") != std::string::npos) {
            if (!isBatchFile(argv.front(), folder, searchPath, exists)) {
                return std::nullopt;
            }
            return "it is a batch file, and Windows would read the argument " + std::to_string(i + 1) +
                   " as commands: an argument of such a file cannot hold \" % ! ^ & | < > ( ) or a line break";
        }
    }
    return std::nullopt;
}

std::optional<std::string> batchFileProblem(const std::vector<std::string>& argv, const fs::path& folder) {
    const char* searchPath = g_getenv("PATH");
    return batchFileProblem(argv, folder, searchPath ? searchPath : "", [](const fs::path& file) {
        std::error_code ec;
        return fs::is_regular_file(file, ec);
    });
}
