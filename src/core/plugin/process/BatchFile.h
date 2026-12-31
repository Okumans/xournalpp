/*
 * Xournal++
 *
 * Programs on Windows: which file is started, and what a batch file may be given. cmd.exe runs batch files and reads
 * their arguments again, so that an argument can run a command (known as BatBadBut). Such arguments are refused. The
 * functions are the same on every system, so that they can be tested everywhere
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
 * The file which is started for `program`, as the C library of Windows looks for it: in `folder`, then in the folders of
 * `searchPath` (a name with a path only in `folder`). A name with a dot is taken as it is, one without gets .com, .exe,
 * .bat and .cmd in turn. Nothing if there is none.
 */
std::optional<fs::path> findProgram(const std::string& program, const fs::path& folder, const std::string& searchPath,
                                    const std::function<bool(const fs::path&)>& exists);

/**
 * What is wrong with these arguments, if `file`, which is started for argv[0], is a batch file and one of them, or the
 * path itself, holds a sign which cmd.exe reads.
 */
std::optional<std::string> batchFileProblem(const std::vector<std::string>& argv, const std::string& file);
