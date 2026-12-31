#include "BackgroundProcess.h"

#include <algorithm>  // for any_of
#include <array>    // for array
#include <utility>  // for move, exchange

#include <gio/gio.h>  // for GSubprocess, GSubprocessLauncher

#ifndef G_OS_WIN32
#include <csignal>  // for signal
#endif

#include "util/PathUtil.h"          // for toGFilename
#include "util/Util.h"              // for isFlatpakInstallation
#include "util/raii/GLibGuards.h"   // for GErrorGuard
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "BatchFile.h"
#include "OutputSink.h"
#include "Pipes.h"
#include "ProcessTree.h"

namespace {
constexpr unsigned DRAIN_TICK_MS = 100;
}  // namespace

struct BackgroundProcess::State {
    struct Stream {
        std::shared_ptr<OutputSink> sink;
        std::unique_ptr<PipeReader> reader;
        bool ended = false;
    };

    xoj::util::GObjectSPtr<GSubprocess> process;
    xoj::util::GObjectSPtr<GCancellable> cancellable;  ///< Of the wait for its end
    ProcessTree tree;
    std::array<Stream, 2> streams;  ///< Output and errors
    std::unique_ptr<PipeWriter> input;
    xoj::util::GSourceURef drain;
    xoj::util::GSourceURef grace;  ///< Runs after stop(): then it is killed
    unsigned drained = 0;          ///< How long it was read since the program ended
    bool exited = false;
    bool stopped = false;
    bool keepsInput = false;
    Done done;  ///< Empty once it was called, or when nobody waits for it any more

    static void finish(const std::shared_ptr<State>& self);
    static void finishIfComplete(const std::shared_ptr<State>& self) {
        if (self->exited && self->streams[0].ended && self->streams[1].ended && !self->tidiesUp()) {
            finish(self);
        }
    }
    /// After stop(): what the program started has all of STOP_MS for its end, also when the program itself is gone
    bool tidiesUp() const { return grace && tree.mayRun(); }
    void closePipes() {
        drain.cancel();
        grace.cancel();
        g_cancellable_cancel(cancellable.get());
        for (Stream& stream: streams) {
            stream.reader.reset();
        }
        input.reset();
    }
};

void BackgroundProcess::State::finish(const std::shared_ptr<State>& self) {
    Done done = std::exchange(self->done, nullptr);
    self->closePipes();
    if (!done) {
        return;
    }
    self->tree.leaveAlone();  // After stop() nothing is left of it, or it was killed
    for (Stream& stream: self->streams) {
        stream.sink->end();
    }
    Result result;
    result.stopped = self->stopped;
    GSubprocess* process = self->process.get();
    if (g_subprocess_get_if_exited(process)) {
        result.code = g_subprocess_get_exit_status(process);
    } else if (g_subprocess_get_if_signaled(process)) {
        result.signal = g_subprocess_get_term_sig(process);
    }
    result.out = self->streams[0].sink->release();
    result.err = self->streams[1].sink->release();
    result.outTruncated = self->streams[0].sink->isTruncated();
    result.errTruncated = self->streams[1].sink->isTruncated();
    done(std::move(result));
}

BackgroundProcess::BackgroundProcess(std::shared_ptr<State> state): state(std::move(state)) {}

BackgroundProcess::~BackgroundProcess() {
    if (state->done) {
        state->tree.kill(state->process.get());
        state->done = nullptr;
        state->closePipes();
    }
}

std::unique_ptr<BackgroundProcess> BackgroundProcess::start(const Request& request, Done done, std::string& error) {
#ifndef G_OS_WIN32
    // A program which ends without reading its input must not end this one
    if (auto* before = signal(SIGPIPE, SIG_IGN); before != SIG_DFL) {
        signal(SIGPIPE, before);
    }
#endif

    std::vector<std::string> command = request.argv;
#ifdef G_OS_WIN32
    // GLib would look for it in the PATH of env, so it is looked for here
    const char* searchPath = g_getenv("PATH");
    const auto found = findProgram(
            command.front(), request.folder, searchPath ? searchPath : "", [](const fs::path& file) {
                const auto name = Util::toGFilename(file);
                return g_file_test(name.c_str(), G_FILE_TEST_EXISTS) && !g_file_test(name.c_str(), G_FILE_TEST_IS_DIR);
            });
    if (found) {
        fs::path file = *found;
        command.front() = Util::toGFilename(file.make_preferred()).c_str();
    } else if (std::any_of(request.env.begin(), request.env.end(),
                           [](const auto& variable) { return !g_ascii_strcasecmp(variable.first.c_str(), "PATH"); })) {
        error = "there is no program of this name";
        return nullptr;
    }
    if (const auto problem = batchFileProblem(request.argv, command.front())) {
        error = *problem;
        return nullptr;
    }
#endif

    auto flags = static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE);
    if (request.input || request.keepInput) {
        flags = static_cast<GSubprocessFlags>(flags | G_SUBPROCESS_FLAGS_STDIN_PIPE);
    }
    xoj::util::GObjectSPtr<GSubprocessLauncher> launcher(g_subprocess_launcher_new(flags), xoj::util::adopt);
    g_subprocess_launcher_set_cwd(launcher.get(), Util::toGFilename(request.folder).c_str());
    ProcessTree::prepare(launcher.get());
    if (!request.env.empty()) {
        // The program is still looked for in the PATH of the application
        char** environment = g_get_environ();
        for (const auto& [name, value]: request.env) {
            environment = value ? g_environ_setenv(environment, name.c_str(), value->c_str(), true) :
                                  g_environ_unsetenv(environment, name.c_str());
        }
        g_subprocess_launcher_set_environ(launcher.get(), environment);
        g_strfreev(environment);
    }

    std::vector<const char*> argv;
    for (const std::string& argument: command) {
        argv.push_back(argument.c_str());
    }
    argv.push_back(nullptr);

    auto state = std::make_shared<State>();
    xoj::util::GErrorGuard failure;
    state->process.reset(g_subprocess_launcher_spawnv(launcher.get(), argv.data(), xoj::util::out_ptr(failure)),
                         xoj::util::adopt);
    if (!state->process) {
        error = failure ? failure->message : "";
        if (Util::isFlatpakInstallation()) {
            error += ". Xournal++ runs as a Flatpak and sees only the programs in it";
        }
        return nullptr;
    }
    state->tree.adopt(state->process.get());
    state->streams[0].sink = request.out ? request.out : std::make_shared<CollectedOutput>();
    state->streams[1].sink = request.err ? request.err : std::make_shared<CollectedOutput>();
    state->cancellable.reset(g_cancellable_new(), xoj::util::adopt);
    state->done = std::move(done);

    const std::array<GInputStream*, 2> pipes = {g_subprocess_get_stdout_pipe(state->process.get()),
                                                g_subprocess_get_stderr_pipe(state->process.get())};
    for (size_t i = 0; i < pipes.size(); ++i) {
        // Weakly: the state owns the reader, which holds this
        state->streams[i].reader =
                PipeReader::start(pipes[i], state->streams[i].sink, [weak = std::weak_ptr<State>(state), i] {
                    if (const auto state = weak.lock()) {
                        state->streams[i].ended = true;
                        state->streams[i].sink->end();
                        State::finishIfComplete(state);
                    }
                });
    }

    state->keepsInput = request.keepInput;
    if (request.input || request.keepInput) {
        state->input = PipeWriter::start(g_subprocess_get_stdin_pipe(state->process.get()));
        if (request.input) {
            state->input->write(*request.input);
        }
        if (!request.keepInput) {
            state->input->closeWhenDone();
        }
    }

    g_subprocess_wait_async(
            state->process.get(), state->cancellable.get(),
            +[](GObject* source, GAsyncResult* result, gpointer data) {
                const std::unique_ptr<std::shared_ptr<State>> state(static_cast<std::shared_ptr<State>*>(data));
                if (!g_subprocess_wait_finish(G_SUBPROCESS(source), result, nullptr) || !(*state)->done) {
                    return;
                }
                (*state)->exited = true;
                if ((*state)->keepsInput) {
                    (*state)->input.reset();  // What it left running sees the end of the input
                }
                (*state)->tree.forgetIfEmpty();
                State::finishIfComplete(*state);
                if ((*state)->done) {
                    // Something it started still has its output open
                    (*state)->drain = g_timeout_add_full(
                            G_PRIORITY_DEFAULT, DRAIN_TICK_MS,
                            +[](gpointer data) -> gboolean {
                                const auto state = *static_cast<std::shared_ptr<State>*>(data);
                                state->tree.forgetIfEmpty();
                                if (state->tidiesUp()) {
                                    return G_SOURCE_CONTINUE;
                                }
                                State::finishIfComplete(state);
                                if (!state->done) {
                                    return G_SOURCE_REMOVE;
                                }
                                // Time in which reading waits for the script does not count, else the last would be
                                // lost
                                for (const State::Stream& stream: state->streams) {
                                    if (!stream.ended && stream.reader->isPaused()) {
                                        return G_SOURCE_CONTINUE;
                                    }
                                }
                                if (++state->drained < DRAIN_MS / DRAIN_TICK_MS) {
                                    return G_SOURCE_CONTINUE;
                                }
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

void BackgroundProcess::stop() {
    if (!state->done || state->stopped) {
        return;
    }
    state->stopped = true;
    state->input.reset();  // Closed: a program which reads it sees its end
    for (State::Stream& stream: state->streams) {
        stream.sink->discard();
    }
    resume();  // What it still writes is read, so that it can end
    state->tree.ask();
    state->grace = g_timeout_add_full(
            G_PRIORITY_DEFAULT, STOP_MS,
            +[](gpointer data) -> gboolean {
                const auto state = *static_cast<std::shared_ptr<State>*>(data);
                state->grace.consume();
                state->tree.kill(state->process.get());
                return G_SOURCE_REMOVE;
            },
            new std::shared_ptr<State>(state),
            +[](gpointer data) { delete static_cast<std::shared_ptr<State>*>(data); });
}

BackgroundProcess::Written BackgroundProcess::write(std::string bytes) {
    PipeWriter* input = state->keepsInput ? state->input.get() : nullptr;
    if (!state->done || !input || !input->isOpen()) {
        return Written::CLOSED;
    }
    if (input->waiting() + bytes.size() > MAX_WAITING) {
        return Written::FULL;
    }
    return input->write(std::move(bytes)) ? Written::TAKEN : Written::CLOSED;
}

void BackgroundProcess::closeInput() {
    if (state->keepsInput && state->input) {
        state->input->closeWhenDone();
    }
}

void BackgroundProcess::resume() {
    for (State::Stream& stream: state->streams) {
        if (stream.reader) {
            stream.reader->resume();
        }
    }
}
