/*
 * Xournal++
 *
 * The pipes of a program, read and written without ever waiting on the main thread
 *
 * @license GNU GPLv2 or later
 */

#pragma once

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
    /// Returns at once, also if the program does not read
    virtual void write(std::string bytes) = 0;
    /// Closes the pipe when all is written
    virtual void closeWhenDone() = 0;

    static std::unique_ptr<PipeWriter> start(GOutputStream* pipe);
};
