#ifdef _WIN32

#include "ThreadPipes.h"

#include <algorithm>           // for min
#include <atomic>              // for atomic
#include <condition_variable>  // for condition_variable
#include <deque>               // for deque
#include <mutex>               // for mutex, unique_lock
#include <utility>             // for move
#include <vector>              // for vector

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <process.h>  // for _beginthreadex
#include <windows.h>

namespace xoj::process {

namespace {
constexpr DWORD CHUNK = 64 * 1024;

/// A thread which runs `body`. A HANDLE, as CancelSynchronousIo needs one: std::thread has none with every compiler
void* startThread(std::function<void()> body) {
    auto* held = new std::function<void()>(std::move(body));
    const auto run = +[](void* data) -> unsigned {
        const std::unique_ptr<std::function<void()>> body(static_cast<std::function<void()>*>(data));
        (*body)();
        return 0;
    };
    auto* handle = reinterpret_cast<void*>(_beginthreadex(nullptr, 0, run, held, 0, nullptr));
    if (!handle) {
        delete held;
    }
    return handle;
}

/**
 * Takes a thread out of a ReadFile or WriteFile which waits. It may be just before the call, so this is repeated until
 * the thread has ended. A thread which can not be reached ends when the program closes the pipe.
 */
void endThread(void* thread) {
    if (!thread) {
        return;
    }
    // By the clock: a wait of 1 ms may take 16, and this is the main thread
    for (const auto end = GetTickCount64() + 200;
         GetTickCount64() < end && WaitForSingleObject(thread, 1) == WAIT_TIMEOUT;) {
        CancelSynchronousIo(thread);
    }
    CloseHandle(thread);
}
}  // namespace

struct ReadThread::State {
    std::mutex mutex;
    std::condition_variable changed;
    bool waiting = false;  ///< Bytes are on their way to the other thread
    bool stopped = false;  ///< Set by the other thread, which is the only one to call `take` and `ended`
    bool paused = false;   ///< Of the other thread only
    std::shared_ptr<void> keep;
    Post post;
    std::function<bool(std::string_view)> take;
    std::function<void()> ended;
};

ReadThread::ReadThread(void* handle, std::shared_ptr<void> keep, Post post, std::function<bool(std::string_view)> take,
                       std::function<void()> ended):
        state(std::make_shared<State>()) {
    state->keep = std::move(keep);
    state->post = std::move(post);
    state->take = std::move(take);
    state->ended = std::move(ended);
    thread = startThread([state = state, handle] {
        std::vector<char> buffer(CHUNK);
        DWORD size = 0;
        while (ReadFile(handle, buffer.data(), CHUNK, &size, nullptr)) {
            if (size == 0) {
                continue;  // An empty write of the program, not the end
            }
            std::unique_lock lock(state->mutex);
            if (state->stopped) {
                return;
            }
            state->waiting = true;
            lock.unlock();
            state->post([state, bytes = std::string(buffer.data(), size)] {
                if (state->stopped) {
                    return;
                }
                state->paused = !state->take(bytes);
                if (!state->paused) {
                    const std::lock_guard lock(state->mutex);
                    state->waiting = false;
                    state->changed.notify_all();
                }
            });
            lock.lock();
            state->changed.wait(lock, [&] { return !state->waiting || state->stopped; });
            if (state->stopped) {
                return;
            }
        }
        state->post([state] {
            if (!state->stopped) {
                state->ended();
            }
        });
    });
}

ReadThread::~ReadThread() {
    {
        const std::lock_guard lock(state->mutex);
        state->stopped = true;
        state->changed.notify_all();
    }
    endThread(thread);
}

bool ReadThread::isPaused() const { return state->paused; }

void ReadThread::resume() {
    state->paused = false;
    const std::lock_guard lock(state->mutex);
    state->waiting = false;
    state->changed.notify_all();
}

struct WriteThread::State {
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::string> waiting;
    size_t bytes = 0;  ///< Of those, and of what is being written
    bool closing = false;
    bool stopped = false;
    std::shared_ptr<void> keep;
    std::function<void()> close;
};

WriteThread::WriteThread(void* handle, std::shared_ptr<void> keep, std::function<void()> close):
        state(std::make_shared<State>()) {
    state->keep = std::move(keep);
    state->close = std::move(close);
    // GLib makes it inheritable: a program which something else starts would hold it, and closing it would not be seen
    SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 0);
    thread = startThread([state = state, handle] {
        std::unique_lock lock(state->mutex);
        while (true) {
            state->changed.wait(lock, [&] { return !state->waiting.empty() || state->closing || state->stopped; });
            if (state->stopped || state->waiting.empty()) {
                break;
            }
            const std::string bytes = std::move(state->waiting.front());
            state->waiting.pop_front();
            lock.unlock();
            size_t written = 0;
            bool failed = false;
            while (written < bytes.size() && !failed) {
                const auto size = static_cast<DWORD>(std::min<size_t>(bytes.size() - written, CHUNK));
                DWORD done = 0;
                failed = !WriteFile(handle, bytes.data() + written, size, &done, nullptr);
                written += done;
            }
            lock.lock();
            state->bytes -= bytes.size();
            if (failed) {
                break;  // The program has closed its end, or has ended
            }
        }
        state->waiting.clear();
        state->bytes = 0;
        state->closing = true;
        lock.unlock();
        state->close();
    });
}

WriteThread::~WriteThread() {
    {
        const std::lock_guard lock(state->mutex);
        state->stopped = true;
        state->changed.notify_all();
    }
    endThread(thread);
}

bool WriteThread::write(std::string bytes) {
    const std::lock_guard lock(state->mutex);
    if (state->closing) {
        return false;
    }
    if (!bytes.empty()) {
        state->bytes += bytes.size();
        state->waiting.push_back(std::move(bytes));
        state->changed.notify_all();
    }
    return true;
}

bool WriteThread::isOpen() const {
    const std::lock_guard lock(state->mutex);
    return !state->closing;
}

size_t WriteThread::waiting() const {
    const std::lock_guard lock(state->mutex);
    return state->bytes;
}

void WriteThread::closeWhenDone() {
    const std::lock_guard lock(state->mutex);
    state->closing = true;
    state->changed.notify_all();
}

}  // namespace xoj::process

#endif
