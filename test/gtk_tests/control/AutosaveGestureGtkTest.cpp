/*
 * Xournal++
 *
 * An autosave which is due while a gesture runs on the canvas waits for its end, so that it does not stall it
 *
 * @license GNU GPLv2 or later
 */

#include <future>
#include <string>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"

#include "ToolFixture.h"

namespace {

/// Runs after every job which was queued before it
class LastJob final: public Job {
public:
    explicit LastJob(std::promise<void>& reached): reached(reached) {}
    JobType getType() override { return JOB_TYPE_AUTOSAVE; }

protected:
    ~LastJob() override = default;
    void run() override { reached.set_value(); }

private:
    std::promise<void>& reached;
};

class AutosaveGestureGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        dir = fs::path(g_get_tmp_dir()) / ("xoj-autosave-gesture-" + std::to_string(getpid()));
        fs::create_directories(dir);
        control->getDocument()->setFilepath(dir / "doc.xopp");
        choose(TOOL_PEN);
        drag(200);
        ASSERT_TRUE(control->getUndoRedoHandler()->isChangedAutosave());
    }
    void TearDown() override {
        if (control) {
            tearDown();
            fs::remove_all(dir);
        }
    }

    /// A mouse event as the canvas gets it, at page coordinates (zoom 1)
    void send(InputEventType type, double x, double y) {
        auto* input = GTK_XOURNAL(xournal->getWidget())->input;
        const auto origin = view->getPixelPosition();
        InputEvent e;
        e.type = type;
        e.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(xournal->getWidget())));
        e.deviceId = device;
        e.timestamp = ++time;
        e.relative = {origin.x + x, origin.y + y};
        e.absolute = e.relative;
        e.button = 1;
        e.state = type == MOTION_EVENT ? GDK_BUTTON1_MASK : GdkModifierType(0);
        e.deviceName = "test device";
        e.deviceClass = INPUT_DEVICE_MOUSE;
        input->dispatchMouseEventForTest(e);
    }
    void press(double y) { send(BUTTON_PRESS_EVENT, 100, y); }
    void release(double y) { send(BUTTON_RELEASE_EVENT, 300, y); }
    void drag(double y) {
        press(y);
        send(MOTION_EVENT, 200, y);
        release(y);
        pump();
    }

    bool autosaved() {
        std::promise<void> reached;
        auto* job = new LastJob(reached);
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
        reached.get_future().wait();
        pump();
        return fs::exists(dir / ".doc.autosave.xopp");
    }

    /// Runs the main loop until the autosave is there, for a few seconds at most
    bool autosavedSoon() {
        const gint64 end = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
        const guint wakeUp = g_timeout_add(10, +[](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr);
        bool there = false;
        while (!there && g_get_monotonic_time() < end) {
            g_main_context_iteration(nullptr, true);
            there = autosaved();
        }
        g_source_remove(wakeUp);
        return there;
    }

    fs::path dir;
    guint32 time = 100;
};

TEST_F(AutosaveGestureGtk, anAutosaveDueDuringAStrokeStartsAfterIt) {
    press(400);
    send(MOTION_EVENT, 200, 400);
    control->autosaveDue();
    EXPECT_FALSE(autosaved()) << "it stalls the stroke";

    release(400);
    EXPECT_TRUE(autosavedSoon());
}

TEST_F(AutosaveGestureGtk, anOpenSelectionDoesNotPostponeAnAutosave) {
    choose(TOOL_SELECT_RECT);
    send(BUTTON_PRESS_EVENT, 50, 150);
    send(MOTION_EVENT, 350, 250);
    send(BUTTON_RELEASE_EVENT, 350, 250);
    pump();
    ASSERT_NE(xournal->getSelection(), nullptr);

    control->autosaveDue();
    EXPECT_TRUE(autosaved());
}

TEST_F(AutosaveGestureGtk, turningAutosaveOffDropsAPostponedOne) {
    press(400);
    control->autosaveDue();
    control->enableAutosave(false);
    release(400);
    pump();
    EXPECT_FALSE(autosavedSoon());
}

}  // namespace
