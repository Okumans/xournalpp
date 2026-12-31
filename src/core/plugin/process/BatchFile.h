/*
 * Xournal++
 *
 * Batch files of Windows: cmd.exe runs them and reads the arguments again, so that an argument can run a command (known
 * as BatBadBut). Such arguments are refused
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <optional>    // for optional
#include <string>      // for string
#include <vector>      // for vector

#include "filesystem.h"  // for path

/**
 * What is wrong with these arguments, if the program is a batch file and one of them holds a sign which cmd.exe reads.
 * The program is looked for as the C library of Windows does it: in `folder`, then in `searchPath`; a name without an
 * ending gets .com, .exe, .bat and .cmd in turn.
 */
std::optional<std::string> batchFileProblem(const std::vector<std::string>& argv, const fs::path& folder,
                                            const std::string& searchPath,
                                            const std::function<bool(const fs::path&)>& exists);
/// With the PATH of the application and the files which there are
std::optional<std::string> batchFileProblem(const std::vector<std::string>& argv, const fs::path& folder);
