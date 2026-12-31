/*
 * Xournal++
 *
 * The program which tests of plugins run (test/helpers/talker.cpp), and whether a program still runs
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <fstream>  // for ifstream
#include <string>   // for string

#include <glib.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>  // for kill
#endif

#include "config-test.h"
#include "filesystem.h"

namespace xoj::test {

inline std::string talkerPath() {
    fs::path path = fs::path(PROJECT_BINARY_DIR) / "test" / "talker";
#ifdef _WIN32
    path += ".exe";
#endif
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
}

/// A line of Lua which gives a script the program of the tests as `talker`
inline std::string talkerInLua() { return "local talker = [==[" + talkerPath() + "]==]\n"; }

inline bool isAlive(long pid) {
    if (pid <= 0) {
        return false;
    }
#ifdef _WIN32
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process) {
        return false;
    }
    const bool runs = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return runs;
#else
    return kill(static_cast<pid_t>(pid), 0) == 0;
#endif
}

inline void endProgram(long pid) {
#ifdef _WIN32
    if (HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid))) {
        TerminateProcess(process, 1);
        CloseHandle(process);
    }
#else
    if (pid > 0) {
        kill(static_cast<pid_t>(pid), SIGKILL);
    }
#endif
}

/// The number a program wrote into the file, 0 while there is none
inline long readPid(const fs::path& file) {
    long pid = 0;
    std::ifstream(file) >> pid;
    return pid;
}

}  // namespace xoj::test
