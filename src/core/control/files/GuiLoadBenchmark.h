/*
 * Xournal++
 *
 * Measures how long it takes until a file is on screen, if XOPP_BENCHMARK_GUI_LOAD is set
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>

#include <gio/gio.h>  // for GApplication
#include <glib.h>     // for gint64

#include "filesystem.h"  // for path

class Document;

class GuiLoadBenchmark final {
public:
    /// @param gtkApp told to quit after the report, if the variable says "quit"
    GuiLoadBenchmark(Document& doc, GApplication* gtkApp): doc(&doc), gtkApp(gtkApp) {}

    /// The file is going to be opened. Empty: a new document
    void start(const fs::path& filepath);
    /// This document comes next
    void documentIsReplaced(const Document& next);
    /** Report the first fully rendered page for the opt-in GUI load benchmark. */
    void reportFirstPageRendered();

private:
    struct Run {
        gint64 startedUs;
        fs::path filepath;
        bool documentInstalled = false;
        bool quitAfterReport = false;
    };

    Document* doc;
    GApplication* gtkApp;
    std::optional<Run> guiLoadBenchmark;
};
