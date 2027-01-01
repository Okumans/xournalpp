/*
 * On Linux and macOS GIO waits for the pipes itself. On Windows it reads a pipe with a ReadFile which waits, in the
 * pool of threads which all of GIO shares: a few programs which stay open would take all of it, and file dialogs,
 * thumbnails and saving would wait. So there every pipe has a thread of its own (ThreadPipes).
 */
#include "Pipes.h"

#include <deque>    // for deque
#include <utility>  // for move

#include <glib.h>  // for G_OS_WIN32

#include "util/raii/GLibGuards.h"  // for GErrorGuard
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

#ifdef G_OS_WIN32
#include "ThreadPipes.h"
#else
#include <glib-unix.h>  // for g_unix_set_fd_nonblocking
#endif

namespace {
/// Below the redrawing of the window: a program which writes without end does not stop it
constexpr int IO_PRIORITY = G_PRIORITY_DEFAULT_IDLE;

#ifndef G_OS_WIN32
constexpr gsize CHUNK = 64 * 1024;

class GioPipeReader final: public PipeReader {
    struct State {
        xoj::util::GObjectSPtr<GInputStream> pipe;
        xoj::util::GObjectSPtr<GCancellable> cancellable;
        std::shared_ptr<OutputSink> sink;
        std::function<void()> ended;
        bool stopped = false;
        bool paused = false;
    };

    static void read(const std::shared_ptr<State>& state) {
        g_input_stream_read_bytes_async(
                state->pipe.get(), CHUNK, IO_PRIORITY, state->cancellable.get(),
                +[](GObject* source, GAsyncResult* result, gpointer data) {
                    const std::unique_ptr<std::shared_ptr<State>> held(static_cast<std::shared_ptr<State>*>(data));
                    const std::shared_ptr<State>& state = *held;
                    GBytes* bytes = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source), result, nullptr);
                    gsize size = 0;
                    const char* content = bytes ? static_cast<const char*>(g_bytes_get_data(bytes, &size)) : nullptr;
                    if (!state->stopped) {
                        if (size == 0) {  // Its end, or an error
                            state->ended();
                        } else {
                            state->sink->take({content, size});
                            state->paused = !state->sink->wantsMore();
                            if (!state->paused) {
                                read(state);
                            }
                        }
                    }
                    if (bytes) {
                        g_bytes_unref(bytes);
                    }
                },
                new std::shared_ptr<State>(state));
    }

public:
    GioPipeReader(GInputStream* pipe, std::shared_ptr<OutputSink> sink, std::function<void()> ended):
            state(std::make_shared<State>()) {
        state->pipe.reset(pipe, xoj::util::ref);
        state->cancellable.reset(g_cancellable_new(), xoj::util::adopt);
        state->sink = std::move(sink);
        state->ended = std::move(ended);
        read(state);
    }
    ~GioPipeReader() override {
        state->stopped = true;
        g_cancellable_cancel(state->cancellable.get());
    }
    void resume() override {
        if (state->paused && state->sink->wantsMore()) {
            state->paused = false;
            read(state);
        }
    }
    bool isPaused() const override { return state->paused; }

private:
    std::shared_ptr<State> state;
};

class GioPipeWriter final: public PipeWriter {
    struct State {
        xoj::util::GObjectSPtr<GOutputStream> pipe;
        xoj::util::GObjectSPtr<GCancellable> cancellable;
        std::deque<std::string> waiting;  ///< The first is being written
        size_t bytes = 0;                 ///< Of those
        bool closing = false;
        bool broken = false;  ///< The program has closed its end, or has ended
    };

    static void writeFirst(const std::shared_ptr<State>& state) {
        const std::string& bytes = state->waiting.front();
        g_output_stream_write_all_async(
                state->pipe.get(), bytes.data(), bytes.size(), IO_PRIORITY, state->cancellable.get(),
                +[](GObject* source, GAsyncResult* result, gpointer data) {
                    const std::unique_ptr<std::shared_ptr<State>> held(static_cast<std::shared_ptr<State>*>(data));
                    const std::shared_ptr<State>& state = *held;
                    // It fails if the program ends without reading all of it
                    state->broken =
                            !g_output_stream_write_all_finish(G_OUTPUT_STREAM(source), result, nullptr, nullptr);
                    state->bytes -= state->waiting.front().size();
                    state->waiting.pop_front();
                    if (state->broken) {
                        state->waiting.clear();
                        state->bytes = 0;
                        close(*state);
                    } else if (!state->waiting.empty()) {
                        writeFirst(state);
                    } else if (state->closing) {
                        close(*state);
                    }
                },
                new std::shared_ptr<State>(state));
    }
    static void close(State& state) { g_output_stream_close(state.pipe.get(), nullptr, nullptr); }

public:
    explicit GioPipeWriter(GOutputStream* pipe): state(std::make_shared<State>()) {
        state->pipe.reset(pipe, xoj::util::ref);
        state->cancellable.reset(g_cancellable_new(), xoj::util::adopt);
        // GLib writes when there is room for something, and waits in write() if there is not room for all of it. A
        // program which does not read its input would stop the whole window, so the pipe must not wait.
        int fd = -1;
        g_object_get(pipe, "fd", &fd, nullptr);
        g_unix_set_fd_nonblocking(fd, TRUE, nullptr);
    }
    ~GioPipeWriter() override {
        g_cancellable_cancel(state->cancellable.get());
        if (state->waiting.empty()) {  // Else when the write which is cancelled has ended
            close(*state);
        }
    }

    bool write(std::string bytes) override {
        if (!isOpen()) {
            return false;
        }
        if (state->waiting.empty() && !bytes.empty()) {
            // What fits into the pipe is there at once, also if this object is gone before the main loop runs
            xoj::util::GErrorGuard failure;
            const gssize done = g_pollable_output_stream_write_nonblocking(G_POLLABLE_OUTPUT_STREAM(state->pipe.get()),
                                                                           bytes.data(), bytes.size(), nullptr,
                                                                           xoj::util::out_ptr(failure));
            if (done >= 0) {
                bytes.erase(0, static_cast<size_t>(done));
            } else if (!g_error_matches(failure.get(), G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK)) {
                state->broken = true;
                close(*state);
                return false;
            }
        }
        if (!bytes.empty()) {
            state->bytes += bytes.size();
            state->waiting.push_back(std::move(bytes));
            if (state->waiting.size() == 1) {
                writeFirst(state);
            }
        }
        return true;
    }
    bool isOpen() const override { return !state->broken && !state->closing; }
    size_t waiting() const override { return state->bytes; }
    void closeWhenDone() override {
        state->closing = true;
        if (state->waiting.empty()) {
            close(*state);
        }
    }

private:
    std::shared_ptr<State> state;
};

#else

/// Runs the function on the main thread, after those which came before it
void postToMain(std::function<void()> fn) {
    g_idle_add_full(
            IO_PRIORITY,
            +[](gpointer data) -> gboolean {
                (*static_cast<std::function<void()>*>(data))();
                return G_SOURCE_REMOVE;
            },
            new std::function<void()>(std::move(fn)),
            +[](gpointer data) { delete static_cast<std::function<void()>*>(data); });
}

/// Keeps the stream, and so its handle, until the thread which uses it is gone
template <class Stream>
std::shared_ptr<void> hold(Stream* stream) {
    g_object_ref(stream);
    return std::shared_ptr<void>(stream, [](void* object) { g_object_unref(object); });
}

void* handleOf(gpointer stream) {
    void* handle = nullptr;
    g_object_get(stream, "handle", &handle, nullptr);
    return handle;
}

class ThreadPipeReader final: public PipeReader {
public:
    ThreadPipeReader(GInputStream* pipe, std::shared_ptr<OutputSink> sink, std::function<void()> ended):
            thread(
                    handleOf(pipe), hold(pipe), postToMain,
                    [sink](std::string_view bytes) {
                        sink->take(bytes);
                        return sink->wantsMore();
                    },
                    std::move(ended)),
            sink(sink) {}
    void resume() override {
        if (thread.isPaused() && sink->wantsMore()) {
            thread.resume();
        }
    }
    bool isPaused() const override { return thread.isPaused(); }

private:
    xoj::process::ReadThread thread;
    std::shared_ptr<OutputSink> sink;
};

class ThreadPipeWriter final: public PipeWriter {
public:
    explicit ThreadPipeWriter(GOutputStream* pipe):
            thread(handleOf(pipe), hold(pipe), [pipe] { g_output_stream_close(pipe, nullptr, nullptr); }) {}
    bool write(std::string bytes) override { return thread.write(std::move(bytes)); }
    bool isOpen() const override { return thread.isOpen(); }
    size_t waiting() const override { return thread.waiting(); }
    void closeWhenDone() override { thread.closeWhenDone(); }

private:
    xoj::process::WriteThread thread;
};

#endif
}  // namespace

std::unique_ptr<PipeReader> PipeReader::start(GInputStream* pipe, std::shared_ptr<OutputSink> sink,
                                              std::function<void()> ended) {
#ifdef G_OS_WIN32
    return std::make_unique<ThreadPipeReader>(pipe, std::move(sink), std::move(ended));
#else
    return std::make_unique<GioPipeReader>(pipe, std::move(sink), std::move(ended));
#endif
}

std::unique_ptr<PipeWriter> PipeWriter::start(GOutputStream* pipe) {
#ifdef G_OS_WIN32
    return std::make_unique<ThreadPipeWriter>(pipe);
#else
    return std::make_unique<GioPipeWriter>(pipe);
#endif
}
