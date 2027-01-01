#include "AreaPaint.h"

#include <cmath>               // for ceil
#include <condition_variable>  // for condition_variable
#include <mutex>               // for mutex, lock_guard
#include <thread>              // for thread
#include <utility>             // for move

#include <cairo.h>

#include "model/Drawing.h"
#include "util/Util.h"  // for execInUiThread
#include "view/DrawingView.h"
#include "view/View.h"

namespace xoj::blocks {
namespace {

/// Up to so many steps and items the good antialiasing; above, the fast one
constexpr size_t STEPS_FINE = 2000;

size_t weight(const Drawing& drawing) {
    size_t weight = 0;
    for (const auto& item: drawing.items()) {
        weight += 1 + item.path.size();
    }
    return weight;
}

/**
 * The paintings which run. At the end of the program they are told to stop, and it waits for them: a thread must not go
 * on in Cairo while the libraries are taken down. What is painted stops between two items.
 */
struct Running {
    std::mutex mutex;
    std::condition_variable ended;
    size_t count = 0;
    std::atomic<bool> stopping{false};

    ~Running() {
        stopping = true;
        std::unique_lock lock(mutex);
        ended.wait(lock, [this]() { return count == 0; });
    }
};
Running& running() {
    static Running r;
    return r;
}

std::function<void()> beforePainting;
std::chrono::milliseconds budget = PAINT_BUDGET;

}  // namespace

void test::setBeforePainting(std::function<void()> hook) { beforePainting = std::move(hook); }
void test::setPaintBudget(std::chrono::milliseconds b) { budget = b; }
std::chrono::milliseconds paintBudget() { return budget; }

void paint(PaintJob& job) {
    const auto started = std::chrono::steady_clock::now();
    const int width = static_cast<int>(std::ceil(job.width * job.scale));
    const int height = static_cast<int>(std::ceil(job.height * job.scale));
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height),
                                        xoj::util::adopt);
    if (cairo_surface_status(surface.get()) != CAIRO_STATUS_SUCCESS) {
        return;
    }
    cairo_surface_set_device_scale(surface.get(), job.scale, job.scale);
    bool finished = false;
    {
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        if (weight(*job.drawing) > STEPS_FINE) {
            cairo_set_antialias(cr.get(), CAIRO_ANTIALIAS_FAST);
            cairo_set_tolerance(cr.get(), 0.25);
        }
        const auto goOn = [&]() {
            return !job.cancelled && !running().stopping && std::chrono::steady_clock::now() - started < job.budget;
        };
        finished = xoj::view::drawDrawing(*job.drawing,
                                          xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_OVER, 1), goOn);
    }
    cairo_surface_flush(surface.get());
    job.took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    if (finished) {
        job.pixels = std::move(surface);
    }
}

bool isCheap(const Drawing& drawing) {
    for (const auto& item: drawing.items()) {
        if (item.gradient) {
            return false;
        }
    }
    return weight(drawing) <= STEPS_AT_ONCE;
}

void paintBeside(std::shared_ptr<PaintJob> job, std::function<void()> done) {
    Running& r = running();
    {
        std::lock_guard lock(r.mutex);
        ++r.count;
    }
    std::thread([job = std::move(job), done = std::move(done), hook = beforePainting, &r]() mutable {
        if (hook) {
            hook();
        }
        paint(*job);
        job.reset();  // `done` holds what it needs
        if (!r.stopping) {
            Util::execInUiThread(std::move(done));
        }
        std::lock_guard lock(r.mutex);
        --r.count;
        r.ended.notify_all();
    }).detach();
}

size_t countPaintingsBeside() {
    std::lock_guard lock(running().mutex);
    return running().count;
}

}  // namespace xoj::blocks
