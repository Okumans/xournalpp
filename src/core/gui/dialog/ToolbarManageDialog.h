/*
 * Xournal++
 *
 * Toolbar edit dialog
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <memory>

#include <gio/gio.h>  // for GListStore
#include <gtk/gtk.h>  // for GtkButton, GtkListView, GtkSingleSelection

#include "util/raii/GObjectSPtr.h"
#include "util/raii/GtkWindowUPtr.h"

class ToolbarData;
class ToolbarModel;
class GladeSearchpath;

class ToolbarManageDialog {
public:
    ToolbarManageDialog(GladeSearchpath* gladeSearchPath, ToolbarModel* model, std::function<void()> callback);
    ~ToolbarManageDialog();

public:
    inline GtkWindow* getWindow() const { return window.get(); }

private:
    static void selectionChangedCallback(GObject* selection, GParamSpec*, ToolbarManageDialog* dlg);

    static void buttonNewCallback(GtkButton* button, ToolbarManageDialog* dlg);
    static void buttonDeleteCallback(GtkButton* button, ToolbarManageDialog* dlg);
    static void buttonCopyCallback(GtkButton* button, ToolbarManageDialog* dlg);

    void addToolbarData(std::unique_ptr<ToolbarData> tbd);
    void entrySelected(ToolbarData* data);

    void updateSelectionData();

    ToolbarData* getSelectedEntry();

private:
    ToolbarModel* tbModel;
    xoj::util::GObjectSPtr<GListStore> store;
    xoj::util::GObjectSPtr<GtkSingleSelection> selection;

    GtkListView* listView;
    GtkWidget* copyButton;
    GtkWidget* deleteButton;

    xoj::util::GtkWindowUPtr window;
    std::function<void()> callback;
};
