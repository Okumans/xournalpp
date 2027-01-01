#include "ProgramRules.h"

#include <algorithm>  // for all_of, any_of, find

#include <glib.h>  // for g_getenv, g_file_test, g_ascii_isalnum

#include "util/PathUtil.h"  // for fromGFilename, toGFilename
#include "util/Util.h"      // for isFlatpakInstallation

#include "BatchFile.h"  // for findProgram

namespace {

/// The file of this name in the folders of PATH which have a full path: a relative one depends on the working folder
std::optional<std::string> findInPath(const std::string& name) {
    const char* searchPath = g_getenv("PATH");
    const std::string folders = searchPath ? searchPath : "";
    for (size_t begin = 0; begin <= folders.size();) {
        const size_t end = std::min(folders.find(G_SEARCHPATH_SEPARATOR, begin), folders.size());
        std::string entry = folders.substr(begin, end - begin);
        begin = end + 1;
#ifdef G_OS_WIN32
        std::erase(entry, '"');
#endif
        const fs::path folder = Util::fromGFilename(entry.c_str());
        if (!folder.is_absolute()) {
            continue;
        }
#ifdef G_OS_WIN32
        const auto found = findProgram(std::string(Util::toGFilename(folder / name).c_str()), folder, "",
                                       [](const fs::path& file) {
                                           const auto path = Util::toGFilename(file);
                                           return g_file_test(path.c_str(), G_FILE_TEST_EXISTS) &&
                                                  !g_file_test(path.c_str(), G_FILE_TEST_IS_DIR);
                                       });
        if (found) {
            fs::path file = *found;
            return std::string(Util::toGFilename(file.make_preferred()).c_str());
        }
#else
        const std::string file = Util::toGFilename(folder / name).c_str();
        if (g_file_test(file.c_str(), G_FILE_TEST_IS_EXECUTABLE) && !g_file_test(file.c_str(), G_FILE_TEST_IS_DIR)) {
            return file;
        }
#endif
    }
    return std::nullopt;
}

}  // namespace

bool isProgramName(const std::string& name) {
    // Plain ASCII: nothing which could look like another name, or change how the question reads
    return !name.empty() && name.front() != '.' && name.front() != '-' &&
           std::all_of(name.begin(), name.end(),
                       [](char c) { return g_ascii_isalnum(c) || c == '.' || c == '_' || c == '-' || c == '+'; });
}

bool isForbiddenVariable(const std::string& name, bool capitalsCount) {
    auto upper = [capitalsCount](std::string text) {
        if (!capitalsCount) {
            std::transform(text.begin(), text.end(), text.begin(), [](char c) { return g_ascii_toupper(c); });
        }
        return text;
    };
    const std::string own = upper(name);
    for (const char* exact: {"PATH", "PATHEXT", "ComSpec", "NoDefaultCurrentDirectoryInExePath"}) {
        if (own == upper(exact)) {
            return true;
        }
    }
    return own.starts_with("LD_") || own.starts_with("DYLD_");
}

std::optional<std::string> applyProgramRules(const std::vector<std::string>& programs,
                                             const std::vector<std::string>& environment,
                                             BackgroundProcess::Request& request) {
    const std::string name = request.argv.front();
    if (std::find(programs.begin(), programs.end(), name) == programs.end()) {
        return "it is not listed under programs= in plugin.ini";
    }
#ifdef G_OS_WIN32
    constexpr bool capitalsCount = false;
#else
    constexpr bool capitalsCount = true;
#endif
    for (const auto& [variable, value]: request.env) {
        if (isForbiddenVariable(variable, capitalsCount)) {
            return "env." + variable +
                   " cannot be set with programs= in plugin.ini: it decides which program runs, or what it loads";
        }
        const bool listed = std::any_of(environment.begin(), environment.end(), [&](const std::string& other) {
            return capitalsCount ? other == variable : g_ascii_strcasecmp(other.c_str(), variable.c_str()) == 0;
        });
        if (!listed) {
            return "env." + variable + " is not listed under environment= in plugin.ini";
        }
    }
#ifdef G_OS_WIN32
    // Else cmd.exe, which runs batch files, looks for what they call in the working folder first
    request.env["NoDefaultCurrentDirectoryInExePath"] = "1";
#endif
    const auto file = findInPath(name);
    if (!file) {
        std::string error = "there is no program of this name in PATH";
        noteFlatpak(error);
        return error;
    }
    request.argv.front() = *file;
    return std::nullopt;
}

void noteFlatpak(std::string& error) {
    if (Util::isFlatpakInstallation()) {
        error += ". Xournal++ runs as a Flatpak and sees only the programs in it";
    }
}
