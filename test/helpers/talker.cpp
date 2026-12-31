/*
 * Xournal++
 *
 * The program which the tests of plugins run, instead of programs of others: it does what its arguments say, one after
 * the other, on every system. Its output is not buffered.
 *
 *   print TEXT, eprint TEXT   TEXT to the output, to the error output
 *   hex HEX                   these bytes to the output
 *   zeros N, ezeros N         N zero bytes
 *   lines N                   the lines 1 to N
 *   endless                   the line x, again and again, until it is ended or nobody reads
 *   ignore-term               goes on when it is asked to end with TERM
 *   args ...                  every argument which follows, each followed by |
 *   cwd                       the working folder
 *   echo                      copies the input to the output, to its end
 *   count                     reads the input to its end and prints the number of bytes
 *   close-input, close-output
 *   sleep MS
 *   pid FILE                  writes its own number into FILE
 *   spawn FILE MS             starts itself with `sleep MS` and writes the number of that program into FILE
 *   wait                      waits for that program
 *   die                       ends itself with the signal TERM (with exit code 1 on Windows)
 *   exit N
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>  // for min
#include <array>      // for array
#include <csignal>    // for raise, SIGTERM
#include <cstdio>     // for fwrite, fread
#include <cstdlib>    // for atoi, atol
#include <string>     // for string

#include <gio/gio.h>  // for GSubprocess

#ifdef _WIN32
#include <fcntl.h>    // for _O_BINARY
#include <io.h>       // for _setmode, _close
#include <process.h>  // for _getpid
#else
#include <unistd.h>  // for close, getpid
#endif

namespace {

void put(const std::string& bytes, FILE* to = stdout) {
    std::fwrite(bytes.data(), 1, bytes.size(), to);
    std::fflush(to);
}

void writeNumber(const char* file, const std::string& number) {
    g_file_set_contents(file, number.c_str(), -1, nullptr);
}

void closeStream(int fd) {
#ifdef _WIN32
    _close(fd);
#else
    close(fd);
#endif
}

long ownNumber() {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
    _setmode(2, _O_BINARY);
    char** wide = g_win32_get_command_line();  // UTF-8, whatever the code page is
    argv = wide;
    argc = static_cast<int>(g_strv_length(wide));
#endif
    GSubprocess* child = nullptr;
    int i = 1;
    const auto next = [&]() -> const char* { return i < argc ? argv[i++] : ""; };
    std::array<char, 4096> buffer{};
    while (i < argc) {
        const std::string command = next();
        if (command == "print") {
            put(next());
        } else if (command == "eprint") {
            put(next(), stderr);
        } else if (command == "hex") {
            std::string bytes;
            for (const std::string hex = next(); bytes.size() * 2 + 1 < hex.size();) {
                bytes.push_back(static_cast<char>(std::stoi(hex.substr(bytes.size() * 2, 2), nullptr, 16)));
            }
            put(bytes);
        } else if (command == "zeros" || command == "ezeros") {
            for (long left = std::atol(next()); left > 0; left -= static_cast<long>(buffer.size())) {
                put(std::string(std::min<size_t>(buffer.size(), static_cast<size_t>(left)), '\0'),
                    command == "zeros" ? stdout : stderr);
            }
        } else if (command == "lines") {
            std::string lines;
            for (long n = 1, last = std::atol(next()); n <= last; ++n) {
                lines += std::to_string(n) + "\n";
                if (lines.size() >= buffer.size() || n == last) {
                    put(lines);
                    lines.clear();
                }
            }
        } else if (command == "endless") {
            std::string lines;
            while (lines.size() < buffer.size()) {
                lines += "x\n";
            }
            while (std::fwrite(lines.data(), 1, lines.size(), stdout) == lines.size() && std::fflush(stdout) == 0) {}
        } else if (command == "ignore-term") {
#ifndef _WIN32
            std::signal(SIGTERM, SIG_IGN);
#endif
        } else if (command == "args") {
            while (i < argc) {
                put(std::string(next()) + "|");
            }
        } else if (command == "cwd") {
            char* folder = g_get_current_dir();
            put(folder);
            g_free(folder);
        } else if (command == "echo" || command == "count") {
            size_t total = 0;
            // Byte by byte as far as the buffer of the library goes: it must not wait for a full one
#ifdef _WIN32
            for (int size; (size = _read(0, buffer.data(), static_cast<unsigned>(buffer.size()))) > 0;) {
#else
            for (ssize_t size; (size = read(0, buffer.data(), buffer.size())) > 0;) {
#endif
                total += static_cast<size_t>(size);
                if (command == "echo") {
                    put({buffer.data(), static_cast<size_t>(size)});
                }
            }
            if (command == "count") {
                put(std::to_string(total));
            }
        } else if (command == "close-input") {
            closeStream(0);
        } else if (command == "close-output") {
            closeStream(1);
            closeStream(2);
        } else if (command == "sleep") {
            g_usleep(static_cast<gulong>(std::atol(next())) * 1000);
        } else if (command == "pid") {
            writeNumber(next(), std::to_string(ownNumber()));
        } else if (command == "spawn") {
            const char* file = next();
            const char* milliseconds = next();
            child = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, nullptr, argv[0], "sleep", milliseconds, nullptr);
            if (!child) {
                return 120;
            }
            writeNumber(file, g_subprocess_get_identifier(child));
        } else if (command == "wait") {
            if (child) {
                g_subprocess_wait(child, nullptr, nullptr);
            }
        } else if (command == "die") {
#ifdef _WIN32
            return 1;
#else
            std::signal(SIGTERM, SIG_DFL);
            std::raise(SIGTERM);
#endif
        } else if (command == "exit") {
            return std::atoi(next());
        } else {
            put("talker does not know " + command + "\n", stderr);
            return 121;
        }
    }
    return 0;
}
