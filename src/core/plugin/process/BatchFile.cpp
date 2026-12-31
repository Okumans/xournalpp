#include "BatchFile.h"

#include <algorithm>  // for transform, min

#include <glib.h>  // for g_ascii_tolower, G_SEARCHPATH_SEPARATOR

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

}  // namespace

std::optional<fs::path> findProgram(const std::string& program, const fs::path& folder, const std::string& searchPath,
                                    const std::function<bool(const fs::path&)>& exists) {
    const size_t slash = program.find_last_of("/\\");
    std::vector<fs::path> folders = {folder};
    if (slash == std::string::npos) {
        for (size_t begin = 0; begin <= searchPath.size();) {
            const size_t end = std::min(searchPath.find(G_SEARCHPATH_SEPARATOR, begin), searchPath.size());
            std::string entry = searchPath.substr(begin, end - begin);
            std::erase(entry, '"');  // Windows allows them around a folder
            if (!entry.empty()) {
                folders.push_back(Util::fromGFilename(entry.c_str()));
            }
            begin = end + 1;
        }
    }
    // npm puts "claude", a script for other systems, beside "claude.cmd": a name without a dot is never taken as it is
    const bool hasEnding = program.find('.', slash == std::string::npos ? 0 : slash) != std::string::npos;
    const auto endings = hasEnding ? std::vector<const char*>{""} :
                                     std::vector<const char*>{".com", ".exe", ".bat", ".cmd"};
    for (const fs::path& in: folders) {
        for (const char* ending: endings) {
            fs::path file = in / Util::fromGFilename((program + ending).c_str());  // An absolute one replaces `in`
            if (exists(file)) {
                return file;
            }
        }
    }
    return std::nullopt;
}

std::optional<std::string> batchFileProblem(const std::vector<std::string>& argv, const std::string& file) {
    if (!isBatchName(file) && !isBatchName(argv.front())) {
        return std::nullopt;
    }
    // Of the path only what cmd.exe reads inside of quotation marks, too: GLib quotes only what has a space
    if (file.find_first_of("%!^&") != std::string::npos) {
        return "it is a batch file, and Windows would read its path as commands: it cannot hold % ! ^ or &";
    }
    for (size_t i = 1; i < argv.size(); ++i) {
        if (argv[i].find_first_of("\"%!^&|<>\r\n") != std::string::npos) {
            return "it is a batch file, and Windows would read the argument " + std::to_string(i + 1) +
                   " as commands: an argument of such a file cannot hold \" % ! ^ & | < > or a line break";
        }
    }
    return std::nullopt;
}
