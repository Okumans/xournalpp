/*
 * Xournal++
 *
 * A picture file which is unpacked beside the main thread
 *
 * @license GNU GPLv2 or later
 */

#include "PictureDecoding.h"

#include <algorithm>           // for max
#include <condition_variable>  // for condition_variable
#include <mutex>               // for mutex
#include <utility>             // for exchange, move
#include <vector>              // for vector

#include <gio/gio.h>  // for GTask

#include "Drawing.h"  // for Drawing

struct PictureDecoding::State {
    explicit State(std::shared_ptr<const std::string> bytes): bytes(std::move(bytes)) {}

    /// Unpacks, on the thread which calls. Nothing if another one has begun. @param onlyIfWanted as the thread does
    void decodeUnlessBegun(bool onlyIfWanted);
    void tell();  ///< On the main thread

    const std::shared_ptr<const std::string> bytes;

    std::mutex mutex;
    std::condition_variable finished;
    bool begun = false;
    bool done = false;
    bool readable = false;
    bool wanted = true;                       ///< Somebody holds the PictureDecoding
    bool needed = false;                      ///< See unpackInAnyCase()
    std::shared_ptr<const Drawing> unpacked;  ///< Keeps the picture unpacked, also for drawings of the same bytes
    std::vector<std::function<void(bool)>> waiting;
};

PictureDecoding::PictureDecoding(std::shared_ptr<State> state, xoj::util::Size<int> size, size_t cost,
                                 std::shared_ptr<PictureAllowance> allowance):
        state(std::move(state)), headerSize(size), cost(cost), allowance(std::move(allowance)) {
    *this->allowance += cost;
}

size_t PictureDecoding::costOf(const std::string& bytes, xoj::util::Size<int> size) {
    constexpr size_t BYTES_OF_A_PIXEL = 4;
    return std::max(static_cast<size_t>(size.width) * static_cast<size_t>(size.height),
                    bytes.size() / BYTES_OF_A_PIXEL);
}

PictureDecoding::~PictureDecoding() {
    *allowance -= cost;
    std::lock_guard lock(state->mutex);
    state->wanted = false;
    state->unpacked.reset();  // The task may hold the state a while longer
}

auto PictureDecoding::start(std::shared_ptr<const std::string> bytes, xoj::util::Size<int> size,
                            std::shared_ptr<PictureAllowance> allowance) -> std::shared_ptr<PictureDecoding> {
    using Shared = std::shared_ptr<State>;
    const size_t cost = costOf(*bytes, size);
    auto state = std::make_shared<State>(std::move(bytes));
    std::shared_ptr<PictureDecoding> self(new PictureDecoding(state, size, cost, std::move(allowance)));
    GTask* task = g_task_new(
            nullptr, nullptr,
            +[](GObject*, GAsyncResult* result, gpointer) {
                (*static_cast<Shared*>(g_task_get_task_data(G_TASK(result))))->tell();
            },
            nullptr);
    g_task_set_task_data(task, new Shared(state), +[](gpointer d) { delete static_cast<Shared*>(d); });
    g_task_run_in_thread(
            task, +[](GTask* task, gpointer, gpointer data, GCancellable*) {
                (*static_cast<Shared*>(data))->decodeUnlessBegun(true);
                g_task_return_boolean(task, true);
            });
    g_object_unref(task);
    return self;
}

void PictureDecoding::State::decodeUnlessBegun(bool onlyIfWanted) {
    {
        std::lock_guard lock(mutex);
        if (begun || (onlyIfWanted && !wanted && !needed)) {
            return;
        }
        begun = true;
    }
    DrawingItem item;
    item.type = DrawingItem::Type::Image;
    item.box = {0, 0, 1, 1};
    item.image = bytes;
    Drawing::Problem problem;
    auto drawing = Drawing::make({item}, problem);
    {
        std::lock_guard lock(mutex);
        readable = drawing != nullptr;
        if (wanted) {
            unpacked = std::move(drawing);
        }
        done = true;
    }
    finished.notify_all();
}

void PictureDecoding::State::tell() {
    std::vector<std::function<void(bool)>> now;
    bool ok = false;
    {
        std::lock_guard lock(mutex);
        if (!done) {
            return;
        }
        ok = readable;
        now = std::exchange(waiting, {});
    }
    for (const auto& then: now) {
        then(ok);
    }
}

auto PictureDecoding::pixels() const -> cairo_surface_t* {
    std::lock_guard lock(state->mutex);
    return state->unpacked ? state->unpacked->imageOf(0) : nullptr;
}

auto PictureDecoding::size() const -> xoj::util::Size<int> {
    cairo_surface_t* surface = pixels();
    return surface ? xoj::util::Size<int>{cairo_image_surface_get_width(surface),
                                          cairo_image_surface_get_height(surface)} :
                     headerSize;
}

auto PictureDecoding::isBroken() const -> bool {
    std::lock_guard lock(state->mutex);
    return state->done && !state->readable;
}

auto PictureDecoding::wait() const -> cairo_surface_t* {
    state->decodeUnlessBegun(false);
    {
        std::unique_lock lock(state->mutex);
        state->finished.wait(lock, [this] { return state->done; });
    }
    return pixels();
}

void PictureDecoding::unpackInAnyCase() {
    std::lock_guard lock(state->mutex);
    state->needed = true;
}

void PictureDecoding::whenDone(std::function<void(bool)> then) {
    bool ok = false;
    {
        std::lock_guard lock(state->mutex);
        if (!state->done) {
            state->waiting.emplace_back(std::move(then));
            return;
        }
        ok = state->readable;
    }
    then(ok);
}
