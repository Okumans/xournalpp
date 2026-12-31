#include "BackgroundProcess.h"

#include <algorithm>  // for min
#include <array>      // for array
#include <utility>    // for move, exchange

#include <gio/gio.h>  // for GSubprocess, GSubprocessLauncher

#ifdef G_OS_WIN32
#ifndef NOMINMAX
#define NOMINMAX  // for std::min
#endif
#include <windows.h>
#else
#include <csignal>  // for kill, signal

#include <glib-unix.h>  // for g_unix_set_fd_nonblocking
#include <unistd.h>     // for setsid
#endif

#include "util/PathUtil.h"          // for toGFilename
#include "util/raii/GLibGuards.h"   // for GErrorGuard
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr
#include "util/raii/GSourceURef.h"  // for GSourceURef

namespace {
/// Below the redrawing of the window: a program which writes without end does not stop it
constexpr int IO_PRIORITY = G_PRIORITY_DEFAULT_IDLE;
constexpr gsize CHUNK = 64 * 1024;

#ifndef G_OS_WIN32
/// Runs between fork and exec: only async-signal-safe calls
void childSetup(gpointer) {
    setsid();  // a group of its own, and no terminal to ask for a password on
    signal(SIGPIPE, SIG_DFL);
}

/**
 * GLib writes to a pipe when there is room for something, and waits in write() if there is not room for all of it.
 * A program which does not read its input would stop the whole window, so the pipe must not wait.
 */
void neverWaitOnWriting(GOutputStream* pipe) {
    int fd = -1;
    g_object_get(pipe, "fd", &fd, nullptr);
    g_unix_set_fd_nonblocking(fd, TRUE, nullptr);
}
#endif

/// The program and all it starts
class ProcessTree {
public:
    ProcessTree() = default;
    ProcessTree(const ProcessTree&) = delete;
    ProcessTree& operator=(const ProcessTree&) = delete;
    ~ProcessTree() {
#ifdef G_OS_WIN32
        if (job) {
            CloseHandle(job);
        }
#endif
    }

    /// Right after the start, while the program is surely still the one with this identifier
    void adopt(GSubprocess* process) {
        const char* identifier = g_subprocess_get_identifier(process);
        if (!identifier) {
            return;  // It has ended already
        }
        const auto pid = g_ascii_strtoull(identifier, nullptr, 10);
#ifdef G_OS_WIN32
        job = CreateJobObjectW(nullptr, nullptr);
        if (!job) {
            return;
        }
        if (HANDLE handle = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid))) {
            AssignProcessToJobObject(job, handle);
            CloseHandle(handle);
        }
#else
        group = static_cast<pid_t>(pid);
#endif
    }

    void kill(GSubprocess* process) {
#ifdef G_OS_WIN32
        if (job) {
            TerminateJobObject(job, 1);
        }
#else
        if (group > 0) {
            ::kill(-group, SIGKILL);
        }
#endif
        g_subprocess_force_exit(process);
    }

private:
#ifdef G_OS_WIN32
    HANDLE job = nullptr;
#else
    pid_t group = 0;
#endif
};

}  // namespace

struct BackgroundProcess::State {
    struct Stream {
        GInputStream* pipe = nullptr;  ///< The subprocess owns it
        std::string data;
        bool truncated = false;
        bool ended = false;
    };

    xoj::util::GObjectSPtr<GSubprocess> process;
    xoj::util::GObjectSPtr<GCancellable> cancellable;
    ProcessTree tree;
    std::array<Stream, 2> streams;  ///< Output and errors
    std::string input;
    xoj::util::GSourceURef drain;
    bool exited = false;
    Done done;  ///< Empty once it was called, or when nobody waits for it any more

    static void read(const std::shared_ptr<State>& self, Stream& stream);
    static void finish(const std::shared_ptr<State>& self);
    static void finishIfComplete(const std::shared_ptr<State>& self) {
        if (self->exited && self->streams[0].ended && self->streams[1].ended) {
            finish(self);
        }
    }
    void abandon() {
        done = nullptr;
        drain.cancel();
        g_cancellable_cancel(cancellable.get());
    }
};

void BackgroundProcess::State::read(const std::shared_ptr<State>& self, Stream& stream) {
    struct Read {
        std::shared_ptr<State> state;
        Stream* stream;
    };
    g_input_stream_read_bytes_async(
            stream.pipe, CHUNK, IO_PRIORITY, self->cancellable.get(),
            +[](GObject* source, GAsyncResult* result, gpointer data) {
                const std::unique_ptr<Read> read(static_cast<Read*>(data));
                GBytes* bytes = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source), result, nullptr);
                if (!read->state->done) {
                    if (bytes) {
                        g_bytes_unref(bytes);
                    }
                    return;
                }
                Stream& stream = *read->stream;
                gsize size = 0;
                const char* content = bytes ? static_cast<const char*>(g_bytes_get_data(bytes, &size)) : nullptr;
                if (size == 0) {  // Its end, or an error
                    stream.ended = true;
                } else {
                    const size_t kept = std::min<size_t>(size, MAX_OUTPUT - stream.data.size());
                    stream.data.append(content, kept);
                    stream.truncated = stream.truncated || kept < size;
                }
                if (bytes) {
                    g_bytes_unref(bytes);
                }
                if (stream.ended) {
                    finishIfComplete(read->state);
                } else {
                    State::read(read->state, stream);
                }
            },
            new Read{self, &stream});
}

void BackgroundProcess::State::finish(const std::shared_ptr<State>& self) {
    Done done = std::exchange(self->done, nullptr);
    self->drain.cancel();
    g_cancellable_cancel(self->cancellable.get());
    if (!done) {
        return;
    }
    Result result;
    GSubprocess* process = self->process.get();
    if (g_subprocess_get_if_exited(process)) {
        result.code = g_subprocess_get_exit_status(process);
    } else if (g_subprocess_get_if_signaled(process)) {
        result.signal = g_subprocess_get_term_sig(process);
    }
    result.out = std::move(self->streams[0].data);
    result.err = std::move(self->streams[1].data);
    result.outTruncated = self->streams[0].truncated;
    result.errTruncated = self->streams[1].truncated;
    done(std::move(result));
}

BackgroundProcess::BackgroundProcess(std::shared_ptr<State> state): state(std::move(state)) {}

BackgroundProcess::~BackgroundProcess() {
    if (state->done) {
        state->tree.kill(state->process.get());
        state->abandon();
    }
}

std::unique_ptr<BackgroundProcess> BackgroundProcess::start(const Request& request, Done done, std::string& error) {
#ifndef G_OS_WIN32
    // A program which ends without reading its input must not end this one
    if (auto* before = signal(SIGPIPE, SIG_IGN); before != SIG_DFL) {
        signal(SIGPIPE, before);
    }
#endif

    auto flags = static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE);
    if (request.input) {
        flags = static_cast<GSubprocessFlags>(flags | G_SUBPROCESS_FLAGS_STDIN_PIPE);
    }
    xoj::util::GObjectSPtr<GSubprocessLauncher> launcher(g_subprocess_launcher_new(flags), xoj::util::adopt);
    g_subprocess_launcher_set_cwd(launcher.get(), Util::toGFilename(request.folder).c_str());
#ifndef G_OS_WIN32
    g_subprocess_launcher_set_child_setup(launcher.get(), childSetup, nullptr, nullptr);
#endif

    std::vector<const char*> argv;
    for (const std::string& argument: request.argv) {
        argv.push_back(argument.c_str());
    }
    argv.push_back(nullptr);

    auto state = std::make_shared<State>();
    xoj::util::GErrorGuard failure;
    state->process.reset(g_subprocess_launcher_spawnv(launcher.get(), argv.data(), xoj::util::out_ptr(failure)),
                         xoj::util::adopt);
    if (!state->process) {
        error = failure ? failure->message : "";
        return nullptr;
    }
    state->tree.adopt(state->process.get());
    state->cancellable.reset(g_cancellable_new(), xoj::util::adopt);
    state->done = std::move(done);

    state->streams[0].pipe = g_subprocess_get_stdout_pipe(state->process.get());
    state->streams[1].pipe = g_subprocess_get_stderr_pipe(state->process.get());
    for (State::Stream& stream: state->streams) {
        State::read(state, stream);
    }

    if (request.input) {
        state->input = *request.input;
        GOutputStream* inputPipe = g_subprocess_get_stdin_pipe(state->process.get());
#ifndef G_OS_WIN32
        neverWaitOnWriting(inputPipe);
#endif
        g_output_stream_write_all_async(
                inputPipe, state->input.data(), state->input.size(), IO_PRIORITY, state->cancellable.get(),
                +[](GObject* source, GAsyncResult* result, gpointer data) {
                    const std::unique_ptr<std::shared_ptr<State>> state(static_cast<std::shared_ptr<State>*>(data));
                    // It fails if the program ends without reading all of it
                    g_output_stream_write_all_finish(G_OUTPUT_STREAM(source), result, nullptr, nullptr);
                    g_output_stream_close(G_OUTPUT_STREAM(source), nullptr, nullptr);
                },
                new std::shared_ptr<State>(state));
    }

    g_subprocess_wait_async(
            state->process.get(), state->cancellable.get(),
            +[](GObject* source, GAsyncResult* result, gpointer data) {
                const std::unique_ptr<std::shared_ptr<State>> state(static_cast<std::shared_ptr<State>*>(data));
                if (!g_subprocess_wait_finish(G_SUBPROCESS(source), result, nullptr) || !(*state)->done) {
                    return;
                }
                (*state)->exited = true;
                State::finishIfComplete(*state);
                if ((*state)->done) {
                    // Something it started still has its output open
                    (*state)->drain = g_timeout_add_full(
                            G_PRIORITY_DEFAULT, DRAIN_MS,
                            +[](gpointer data) -> gboolean {
                                const auto state = *static_cast<std::shared_ptr<State>*>(data);
                                state->drain.consume();
                                State::finish(state);
                                return G_SOURCE_REMOVE;
                            },
                            new std::shared_ptr<State>(*state),
                            +[](gpointer data) { delete static_cast<std::shared_ptr<State>*>(data); });
                }
            },
            new std::shared_ptr<State>(state));

    return std::unique_ptr<BackgroundProcess>(new BackgroundProcess(std::move(state)));
}
