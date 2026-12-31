#include "Pipes.h"

#include <deque>    // for deque
#include <utility>  // for move

#include <glib.h>  // for G_OS_WIN32

#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

#ifndef G_OS_WIN32
#include <glib-unix.h>  // for g_unix_set_fd_nonblocking
#endif

namespace {
/// Below the redrawing of the window: a program which writes without end does not stop it
constexpr int IO_PRIORITY = G_PRIORITY_DEFAULT_IDLE;
constexpr gsize CHUNK = 64 * 1024;

class GioPipeReader final: public PipeReader {
    struct State {
        xoj::util::GObjectSPtr<GInputStream> pipe;
        xoj::util::GObjectSPtr<GCancellable> cancellable;
        std::shared_ptr<OutputSink> sink;
        std::function<void()> ended;
        bool stopped = false;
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
                            read(state);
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

private:
    std::shared_ptr<State> state;
};

class GioPipeWriter final: public PipeWriter {
    struct State {
        xoj::util::GObjectSPtr<GOutputStream> pipe;
        xoj::util::GObjectSPtr<GCancellable> cancellable;
        std::deque<std::string> waiting;  ///< The first is being written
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
                    state->waiting.pop_front();
                    if (state->broken) {
                        state->waiting.clear();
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
#ifndef G_OS_WIN32
        // GLib writes when there is room for something, and waits in write() if there is not room for all of it. A
        // program which does not read its input would stop the whole window, so the pipe must not wait.
        int fd = -1;
        g_object_get(pipe, "fd", &fd, nullptr);
        g_unix_set_fd_nonblocking(fd, TRUE, nullptr);
#endif
    }
    ~GioPipeWriter() override { g_cancellable_cancel(state->cancellable.get()); }

    void write(std::string bytes) override {
        if (state->broken || state->closing || bytes.empty()) {
            return;
        }
        state->waiting.push_back(std::move(bytes));
        if (state->waiting.size() == 1) {
            writeFirst(state);
        }
    }
    void closeWhenDone() override {
        state->closing = true;
        if (state->waiting.empty()) {
            close(*state);
        }
    }

private:
    std::shared_ptr<State> state;
};
}  // namespace

std::unique_ptr<PipeReader> PipeReader::start(GInputStream* pipe, std::shared_ptr<OutputSink> sink,
                                              std::function<void()> ended) {
    return std::make_unique<GioPipeReader>(pipe, std::move(sink), std::move(ended));
}

std::unique_ptr<PipeWriter> PipeWriter::start(GOutputStream* pipe) { return std::make_unique<GioPipeWriter>(pipe); }
