/*
 * Xournal++
 *
 * A thread for each pipe of a program, for Windows. Only Windows and the standard library, nothing of GLib.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#ifdef _WIN32

#include <cstddef>      // for size_t
#include <functional>   // for function
#include <memory>       // for shared_ptr
#include <string>       // for string
#include <string_view>  // for string_view

namespace xoj::process {

/// Runs a function on the thread which made the reader, after those which were posted before
using Post = std::function<void(std::function<void()>)>;

/**
 * Reads with a ReadFile which waits, and hands the bytes over with `post`. The next are read when these are taken, so
 * nothing piles up. `take` returns false to pause the reading until resume(). Destroying it ends the thread; `take` and
 * `ended` are not called any more then.
 */
class ReadThread {
public:
    /// `keep` is held as long as the thread uses the handle
    ReadThread(void* handle, std::shared_ptr<void> keep, Post post, std::function<bool(std::string_view)> take,
               std::function<void()> ended);
    ReadThread(const ReadThread&) = delete;
    ReadThread& operator=(const ReadThread&) = delete;
    ~ReadThread();

    /// Both on the thread which made the reader
    bool isPaused() const;
    void resume();

private:
    struct State;
    std::shared_ptr<State> state;
    void* thread = nullptr;
};

/// Writes with a WriteFile which waits. write() and closeWhenDone() return at once
class WriteThread {
public:
    /// `close` closes the pipe; it runs on the thread, once
    WriteThread(void* handle, std::shared_ptr<void> keep, std::function<void()> close);
    WriteThread(const WriteThread&) = delete;
    WriteThread& operator=(const WriteThread&) = delete;
    ~WriteThread();

    /// false: closed, or to be closed
    bool write(std::string bytes);
    bool isOpen() const;
    /// What was taken and is not written yet
    size_t waiting() const;
    void closeWhenDone();

private:
    struct State;
    std::shared_ptr<State> state;
    void* thread = nullptr;
};

}  // namespace xoj::process

#endif
