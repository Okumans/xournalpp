/*
 * Xournal++
 *
 * A program which runs beside the application, for plugins
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for shared_ptr, unique_ptr
#include <optional>    // for optional
#include <string>      // for string
#include <vector>      // for vector

#include "filesystem.h"  // for path

/**
 * Started without a shell. Its output is read while it runs, up to MAX_OUTPUT bytes of each stream; the rest is read
 * and thrown away, so that a program which writes a lot is not held up. It gets a process group of its own (a job
 * object on Windows), so that what it starts ends with it when it is killed.
 */
class BackgroundProcess final {
public:
    static constexpr size_t MAX_OUTPUT = 4 * 1024 * 1024;
    /// How long what a program left behind may go on writing to its output, once the program itself has ended
    static constexpr unsigned DRAIN_MS = 1000;

    struct Request {
        std::vector<std::string> argv;     ///< The program and its arguments
        std::optional<std::string> input;  ///< Written to its input, which is closed then; without it, it is empty
        fs::path folder;                   ///< The working folder
    };

    struct Result {
        std::optional<int> code;    ///< The exit code, if it ended by itself
        std::optional<int> signal;  ///< The signal which ended it, if one did
        std::string out;
        std::string err;
        bool outTruncated = false;
        bool errTruncated = false;
    };

    using Done = std::function<void(Result)>;

    /**
     * @param done is called once, from the main loop, after the program has ended. It may destroy this object.
     * @return nullptr, with the reason in `error`, if the program cannot be started
     */
    static std::unique_ptr<BackgroundProcess> start(const Request& request, Done done, std::string& error);

    /// Kills the program and what it started, if it still runs. `done` is not called after this
    ~BackgroundProcess();
    BackgroundProcess(const BackgroundProcess&) = delete;
    BackgroundProcess& operator=(const BackgroundProcess&) = delete;

private:
    struct State;
    explicit BackgroundProcess(std::shared_ptr<State> state);
    std::shared_ptr<State> state;  ///< The pending reads and waits hold it too
};
