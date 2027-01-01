#include "AreaPaint.h"

#include <algorithm>           // for find, count
#include <cmath>               // for ceil
#include <condition_variable>  // for condition_variable
#include <deque>               // for deque
#include <mutex>               // for mutex, lock_guard
#include <system_error>        // for system_error
#include <thread>              // for thread
#include <utility>             // for move
#include <vector>              // for vector

#include <cairo.h>
#include <glib.h>  // for g_warning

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

/// A long filled path is painted as a whole: Cairo cannot be stopped inside of it
constexpr size_t STEPS_IN_ONE_PIECE = 100;
/// About a megapixel
constexpr size_t PICTURE_PIXELS_AT_ONCE = size_t{1} << 20;

struct Task {
    std::shared_ptr<PaintJob> job;
    std::function<void()> done;
    std::function<void()> before;  ///< Of a test
};

/// The threads which paint, started when they are first needed. They stay, and with them what Pango keeps for each
struct Painters {
    std::mutex mutex;
    std::condition_variable wanted;
    std::deque<Task> waiting;
    std::vector<std::thread> threads;
    std::vector<const void*> owners;  ///< Of the paintings which have not ended, one entry each
    size_t idle = 0;
    std::atomic<bool> stopping{false};
};
Painters& painters() {
    // Never destroyed: a thread of it which waits for work at exit() is none to wait for
    static auto* all = new Painters;
    return *all;
}

std::function<void()> beforePainting;
std::chrono::milliseconds budget = PAINT_BUDGET;
bool noThreads = false;

void work(Painters& p) {
    std::unique_lock lock(p.mutex);
    while (true) {
        ++p.idle;
        p.wanted.wait(lock, [&p]() { return p.stopping || !p.waiting.empty(); });
        --p.idle;
        if (p.stopping) {
            return;
        }
        Task task = std::move(p.waiting.front());
        p.waiting.pop_front();
        lock.unlock();
        if (task.before) {
            task.before();
        }
        paint(*task.job);
        const void* owner = task.job->owner;
        task.job.reset();  // `done` holds what it needs
        lock.lock();
        // Before `done`, which may give the place to another one
        p.owners.erase(std::find(p.owners.begin(), p.owners.end(), owner));
        if (!p.stopping) {
            Util::execInUiThread(std::move(task.done));
        }
    }
}

}  // namespace

void test::setBeforePainting(std::function<void()> hook) { beforePainting = std::move(hook); }
void test::setPaintBudget(std::chrono::milliseconds b) { budget = b; }
void test::setNoThreads(bool none) { noThreads = none; }
std::chrono::milliseconds paintBudget() { return budget; }

void paint(PaintJob& job) {
    const auto started = std::chrono::steady_clock::now();
    const int width = static_cast<int>(std::ceil(job.width * job.scale));
    const int height = static_cast<int>(std::ceil(job.height * job.scale));
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height),
                                        xoj::util::adopt);
    if (cairo_surface_status(surface.get()) != CAIRO_STATUS_SUCCESS) {
        job.noMemory = true;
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
            return !job.cancelled && !painters().stopping && std::chrono::steady_clock::now() - started < job.budget;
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
    size_t picturePixels = 0;
    const auto& items = drawing.items();
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        // A line is stroked in pieces, between which the painting can stop; a filling is painted as a whole
        if (item.gradient || (item.fill && item.path.size() > STEPS_IN_ONE_PIECE)) {
            return false;
        }
        // The time for a picture goes with its own size, however small it is shown
        if (cairo_surface_t* picture = drawing.imageOf(i)) {
            picturePixels += static_cast<size_t>(cairo_image_surface_get_width(picture)) *
                             static_cast<size_t>(cairo_image_surface_get_height(picture));
        }
    }
    if (picturePixels > PICTURE_PIXELS_AT_ONCE) {
        return false;
    }
    return weight(drawing) <= STEPS_AT_ONCE;
}

bool paintBeside(std::shared_ptr<PaintJob> job, std::function<void()> done) {
    Painters& p = painters();
    std::lock_guard lock(p.mutex);
    if (p.idle <= p.waiting.size() && p.threads.size() < MOST_BESIDE && !noThreads) {
        try {
            p.threads.emplace_back(work, std::ref(p));
        } catch (const std::system_error& e) {
            g_warning("No thread to paint a drawing: %s", e.what());
        }
    }
    if (p.threads.empty() || noThreads) {
        return false;
    }
    p.owners.push_back(job->owner);
    p.waiting.push_back({std::move(job), std::move(done), beforePainting});
    p.wanted.notify_one();
    return true;
}

size_t countPaintingsBeside(const void* owner) {
    Painters& p = painters();
    std::lock_guard lock(p.mutex);
    return owner ? static_cast<size_t>(std::count(p.owners.begin(), p.owners.end(), owner)) : p.owners.size();
}

void endPaintings() {
    Painters& p = painters();
    std::vector<std::thread> ending;
    {
        std::lock_guard lock(p.mutex);
        p.stopping = true;
        ending.swap(p.threads);
        p.wanted.notify_all();
    }
    for (std::thread& t: ending) {
        t.join();
    }
    std::lock_guard lock(p.mutex);
    p.waiting.clear();
    p.owners.clear();
    p.stopping = false;  // Tests go on
}

}  // namespace xoj::blocks
