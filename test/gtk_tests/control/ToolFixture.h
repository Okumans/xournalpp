/*
 * Xournal++
 *
 * A window with one page, which has a line of text and a link on it, for tests of the tools
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <memory>
#include <string>

#include <adwaita.h>
#include <cairo-pdf.h>
#include <config-test.h>
#include <glib/gstdio.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/actions/ActionDatabase.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/PositionInputData.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"

#include "DocumentEdit.h"
#include "filesystem.h"

class ToolFixture {
public:
    /// @param saved gets the settings before the application reads them
    void setUp(const std::function<void(Settings&)>& saved_settings = {}) {
        adw_init();
        // Default settings: earlier tests of this process save theirs (cursor type, drawing modes) into the test's
        // own configuration folder. Checked, so that this can never remove a user's file.
        const fs::path saved = Util::getConfigFile("settings.xml");
        ASSERT_NE(saved.string().find("xournalpp-test-xdg"), std::string::npos) << saved;
        fs::remove(saved);
        if (saved_settings) {
            Settings settings(saved);
            saved_settings(settings);
            settings.save();
            settings.flush();
        }
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.ToolCharacterization.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        auto* settings = control->getSettings();
        settings->setAutosaveEnabled(false);
        settings->setDrawDirModsEnabled(false);
        settings->setSnapGrid(false);
        settings->setSnapRotation(false);
        settings->setStrokeFilterEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);

        // A page with a line of text and a link on it
        pdfPath = fs::path(g_get_tmp_dir()) / ("xoj-tool-char-" + std::to_string(getpid()) + ".pdf");
        cairo_surface_t* pdf = cairo_pdf_surface_create(pdfPath.string().c_str(), 595, 842);
        cairo_t* cr = cairo_create(pdf);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 20);
        if (drawPdf) {
            drawPdf(cr);
        } else {
            cairo_tag_begin(cr, CAIRO_TAG_LINK, "uri='https://example.invalid/'");
            cairo_move_to(cr, 60, 600);
            cairo_show_text(cr, "A link on the page");
            cairo_tag_end(cr, CAIRO_TAG_LINK);
        }
        cairo_destroy(cr);
        cairo_surface_destroy(pdf);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdfPath, false, -1, [](bool) {});

        window->show(nullptr);
        pump();
        control->getZoomControl()->setZoomFitMode(false);
        control->getZoomControl()->setZoom(1.0);
        control->getScheduler()->start();
        xournal = window->getXournal();
        view = xournal->getViewFor(0);
        ASSERT_NE(view, nullptr);
        page = control->getDocument()->getPage(0);
        auto* display = gtk_widget_get_display(xournal->getWidget());
        device = DeviceId(gdk_seat_get_pointer(gdk_display_get_default_seat(display)));
    }

    void tearDown() {
        if (control) {
            // Not the one from setUp(): a test which opens another document has deleted it
            if (view = xournal->getViewFor(0); view) {
                view->cancelActiveToolInput();
            }
            xournal->endTextAllPages();
            control->clearSelection();
            control->getScheduler()->stop();
            pump();
        }
        window.reset();
        pump();
        control.reset();
        if (app) {
            g_object_unref(app);
            app = nullptr;
        }
        pump();
        if (!pdfPath.empty()) {
            g_remove(pdfPath.string().c_str());
        }
    }

    static void pump() {
        while (g_main_context_iteration(nullptr, false)) {}
    }

    PositionInputData pos(double x, double y, GdkModifierType state = GdkModifierType(0)) const {
        PositionInputData p{};
        p.x = x;
        p.y = y;
        p.pressure = Point::NO_PRESSURE;
        p.state = state;
        p.deviceId = device;
        return p;
    }

    /// As the toolbar, the menu and the keys choose a tool
    void choose(ToolType type) {
        control->getActionDatabase()->fireChangeActionState(Action::SELECT_TOOL, type);
        pump();
    }

    std::string cursorName() {
        GdkCursor* c = gtk_widget_get_cursor(xournal->getWidget());
        if (!c) {
            return "";
        }
        const char* n = gdk_cursor_get_name(c);
        return n ? n : "texture";
    }

    /// Changes a shown document with it locked
    template <class Change>
    void edit(Change&& change) {
        xoj::test::editDocument(*control, change);
    }

    Stroke* addStroke(double y) {
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(4);
        stroke->addPoint(Point(60, y));
        stroke->addPoint(Point(200, y));
        Stroke* ptr = stroke.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(stroke)); });
        page->firePageChanged();
        return ptr;
    }

    size_t elementCount() const { return page->getSelectedLayer()->getElementsView().size(); }

    /// Draws another PDF; to be set before setUp()
    void (*drawPdf)(cairo_t*) = nullptr;

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    XournalView* xournal = nullptr;
    XojPageView* view = nullptr;
    PageRef page;
    DeviceId device;
    fs::path pdfPath;
};
