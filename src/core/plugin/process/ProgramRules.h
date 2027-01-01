/*
 * Xournal++
 *
 * Which programs a plugin with programs= in its plugin.ini may start. Everything which starts a program for a plugin
 * asks here
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional
#include <string>    // for string
#include <vector>    // for vector

#include "BackgroundProcess.h"  // for BackgroundProcess

/// Whether the text can be listed under programs=: a name, without a path and arguments
bool isProgramName(const std::string& name);

/**
 * Whether a plugin with programs= may not set or remove this variable, even if environment= names it: it decides which
 * program runs, or loads code into it. `capitalsCount` is false on Windows, where "Path" is PATH
 */
bool isForbiddenVariable(const std::string& name, bool capitalsCount);

/**
 * Makes the request one which may be started under programs=: argv[0] must be one of `programs`, and is replaced by the
 * file of this name in the PATH of the application (never one of a folder which the plugin could choose). A variable
 * which `environment` does not name, or which isForbiddenVariable(), is refused.
 * @return what is wrong, nothing if the program may be started
 */
std::optional<std::string> applyProgramRules(const std::vector<std::string>& programs,
                                             const std::vector<std::string>& environment,
                                             BackgroundProcess::Request& request);

/// Adds what a user of a Flatpak has to know when a program cannot be started
void noteFlatpak(std::string& error);
