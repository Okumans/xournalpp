/*
 * Xournal++
 *
 * The pipes of a program, read and written without ever waiting on the main thread
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for unique_ptr, shared_ptr
#include <string>      // for string

#include <gio/gio.h>  // for GInputStream, GOutputStream

#include "OutputSink.h"

/// Reads a pipe to its end. Once destroyed it calls nothing any more
class PipeReader {
public:
    virtual ~PipeReader() = default;
    /// Reads on if it had stopped because the sink wanted no more, and the sink wants more now
    virtual void resume() = 0;
    /// Whether it has stopped for that
    virtual bool isPaused() const = 0;

    /// `ended` is called once, when no more bytes come. It may destroy the reader
    static std::unique_ptr<PipeReader> start(GInputStream* pipe, std::shared_ptr<OutputSink> sink,
                                             std::function<void()> ended);
};

/// Writes to a pipe. Destroying it gives up what is not written yet
class PipeWriter {
public:
    virtual ~PipeWriter() = default;
    /// Takes all of it and returns at once, also if the program does not read. false: the pipe is closed, or is to be
    virtual bool write(std::string bytes) = 0;
    /// false once closeWhenDone() was called, or the program was found to have closed its end
    virtual bool isOpen() const = 0;
    /// How much of what was taken is not written yet. A text counts until all of it is written
    virtual size_t waiting() const = 0;
    /// Closes the pipe when all is written
    virtual void closeWhenDone() = 0;

    static std::unique_ptr<PipeWriter> start(GOutputStream* pipe);
};
