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
#include <map>         // for map
#include <memory>      // for shared_ptr, unique_ptr
#include <optional>    // for optional
#include <string>      // for string
#include <vector>      // for vector

#include "OutputSink.h"  // for OutputSink
#include "filesystem.h"  // for path

/**
 * Started without a shell. Its output is read while it runs, up to CollectedOutput::MAX bytes of each stream; the rest
 * is read and thrown away, so that a program which writes a lot is not held up. What it starts ends with it when it is
 * killed (ProcessTree).
 */
class BackgroundProcess final {
public:
    /**
     * How long what a program left behind may go on writing to its output, once the program itself has ended. Only time
     * in which it is read counts
     */
    static constexpr unsigned DRAIN_MS = 1000;
    /// How long a program which was asked to end with stop() has for it
    static constexpr unsigned STOP_MS = 2000;
    /// How much of what write() was given may wait for the program to read it
    static constexpr size_t MAX_WAITING = 32 * 1024 * 1024;

    struct Request {
        std::vector<std::string> argv;     ///< The program and its arguments
        std::optional<std::string> input;  ///< Written to its input, which is closed then; without it, it is empty
        bool keepInput = false;            ///< The input stays open for write(), also after `input`
        /// Variables which the program gets beside those of the application. One without a value is taken away
        std::map<std::string, std::optional<std::string>> env;
        fs::path folder;                   ///< The working folder
        /// Where the output and the errors go. nullptr: they are collected for the result
        std::shared_ptr<OutputSink> out;
        std::shared_ptr<OutputSink> err;
    };

    struct Result {
        std::optional<int> code;         ///< The exit code, if it ended by itself
        std::optional<int> signal;       ///< The signal which ended it, if one did
        std::optional<std::string> out;  ///< Not there if it was given to a sink of the request
        std::optional<std::string> err;
        bool outTruncated = false;
        bool errTruncated = false;
        bool stopped = false;  ///< stop() was called before this: output may be missing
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

    /**
     * Asks the program and all it started to end, and kills after STOP_MS what is left of them. What they write from
     * now on is thrown away. `done` is called as always, once nothing of them is left and nothing holds the output.
     * Does nothing after the first call, or once `done` was called
     */
    void stop();
    /// Reads on, where a sink wanted no more and wants more now
    void resume();

    enum class Written {
        TAKEN,   ///< It is given to the program, which need not have read it
        CLOSED,  ///< The program has ended or was stopped, has closed its input, or closeInput() was called
        FULL     ///< More than MAX_WAITING would wait: nothing of it was taken
    };
    /// Writes to the input of the program, after what was given before. Returns at once. Only with Request::keepInput
    Written write(std::string bytes);
    /// Closes the input when all is written. Does nothing without Request::keepInput
    void closeInput();

private:
    struct State;
    explicit BackgroundProcess(std::shared_ptr<State> state);
    std::shared_ptr<State> state;  ///< The pending reads and waits hold it too
};
