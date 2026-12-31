/*
 * Xournal++
 *
 * A picture file which is unpacked beside the main thread
 *
 * @license GNU GPLv2 or later
 */

#include "PictureDecoding.h"

#include <utility>  // for exchange, move

#include <gio/gio.h>  // for GTask

#include "Drawing.h"  // for Drawing

using Shared = std::shared_ptr<PictureDecoding>;

PictureDecoding::PictureDecoding(std::shared_ptr<const std::string> bytes, xoj::util::Size<int> size):
        bytes(std::move(bytes)), headerSize(size) {}

auto PictureDecoding::start(std::shared_ptr<const std::string> bytes, xoj::util::Size<int> size) -> Shared {
    Shared self(new PictureDecoding(std::move(bytes), size));
    GTask* task = g_task_new(
            nullptr, nullptr,
            +[](GObject*, GAsyncResult* result, gpointer) {
                (*static_cast<Shared*>(g_task_get_task_data(G_TASK(result))))->tell();
            },
            nullptr);
    g_task_set_task_data(task, new Shared(self), +[](gpointer d) { delete static_cast<Shared*>(d); });
    g_task_run_in_thread(
            task, +[](GTask* task, gpointer, gpointer data, GCancellable*) {
                (*static_cast<Shared*>(data))->decode();
                g_task_return_boolean(task, true);
            });
    g_object_unref(task);
    return self;
}

void PictureDecoding::decode() {
    DrawingItem item;
    item.type = DrawingItem::Type::Image;
    item.box = {0, 0, 1, 1};
    item.image = bytes;
    Drawing::Problem problem;
    auto drawing = Drawing::make({item}, problem);
    {
        std::lock_guard lock(mutex);
        unpacked = std::move(drawing);
        done = true;
    }
    finished.notify_all();
}

void PictureDecoding::tell() {
    std::vector<std::function<void()>> now;
    {
        std::lock_guard lock(mutex);
        now = std::exchange(waiting, {});
    }
    for (const auto& then: now) {
        then();
    }
}

auto PictureDecoding::pixels() const -> cairo_surface_t* {
    std::lock_guard lock(mutex);
    return unpacked ? unpacked->imageOf(0) : nullptr;
}

auto PictureDecoding::size() const -> xoj::util::Size<int> {
    cairo_surface_t* surface = pixels();
    return surface ? xoj::util::Size<int>{cairo_image_surface_get_width(surface),
                                          cairo_image_surface_get_height(surface)} :
                     headerSize;
}

auto PictureDecoding::isBroken() const -> bool {
    std::lock_guard lock(mutex);
    return done && !unpacked;
}

auto PictureDecoding::wait() const -> cairo_surface_t* {
    std::unique_lock lock(mutex);
    finished.wait(lock, [this] { return done; });
    return unpacked ? unpacked->imageOf(0) : nullptr;
}

void PictureDecoding::whenDone(std::function<void()> then) {
    {
        std::lock_guard lock(mutex);
        if (!done) {
            waiting.emplace_back(std::move(then));
            return;
        }
    }
    then();
}
