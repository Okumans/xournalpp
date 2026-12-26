/*
 * Xournal++
 *
 * GTK integration tests: detecting external changes on disk before overwriting a notebook
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "../DocumentEdit.h"
#include "control/Control.h"
#include "control/WorkRecovery.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentCloser.h"
#include "control/files/DocumentOpener.h"
#include "control/files/DocumentSaver.h"
#include "control/jobs/AutosaveJob.h"
#include "control/jobs/SaveJob.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/InsertUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "util/PathUtil.h"
#include "util/raii/GObjectSPtr.h"

#include "filesystem.h"

namespace {

void pump() {
    while (g_main_context_iteration(nullptr, false)) {}
}

void runMainLoop(int milliseconds = 100) {
    const gint64 end = g_get_monotonic_time() + milliseconds * 1000;
    const guint wakeUp = g_timeout_add(10, +[](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr);
    while (g_get_monotonic_time() < end) {
        g_main_context_iteration(nullptr, true);
    }
    g_source_remove(wakeUp);
}

template <class Condition>
bool waitFor(const Condition& condition, int timeoutMs = 5000) {
    const gint64 end = g_get_monotonic_time() + static_cast<gint64>(timeoutMs) * 1000;
    while (!condition()) {
        if (g_get_monotonic_time() > end) {
            return false;
        }
        pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

std::string bytesOf(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void writeBytes(const fs::path& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
}

void writeNotebook(const fs::path& path, size_t pages) {
    DocumentHandler handler;
    Document doc(&handler);
    for (size_t i = 0; i < pages; ++i) {
        doc.addPage(std::make_shared<XojPage>(300, 400));
    }
    SaveHandler saver;
    saver.prepareSave(&doc, path);
    saver.saveTo(path);
    ASSERT_EQ(saver.getErrorMessage(), "");
}

void bumpMtime(const fs::path& path, std::chrono::seconds delta = std::chrono::seconds(10)) {
    const auto now = fs::last_write_time(path);
    fs::last_write_time(path, now + delta);
}

std::vector<AdwMessageDialog*> visibleDialogs() {
    std::vector<AdwMessageDialog*> found;
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l; l = l->next) {
        if (ADW_IS_MESSAGE_DIALOG(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
            found.push_back(ADW_MESSAGE_DIALOG(l->data));
        }
    }
    g_list_free(list);
    return found;
}

GtkWindow* findFileChooser() {
    GtkWindow* found = nullptr;
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l && !found; l = l->next) {
        if (GTK_IS_FILE_CHOOSER(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
            found = GTK_WINDOW(l->data);
        }
    }
    g_list_free(list);
    return found;
}

AdwMessageDialog* findExternalChangeDialog() {
    for (AdwMessageDialog* d: visibleDialogs()) {
        const char* heading = adw_message_dialog_get_heading(d);
        if (heading && std::string(heading).find("changed by another program") != std::string::npos) {
            return d;
        }
    }
    return nullptr;
}

std::string findResponseIdByLabel(AdwMessageDialog* dialog, const std::string& labelFragment) {
    // Try standard numeric response IDs used by XojMsgBox::askQuestion
    for (int id: std::initializer_list<int>{1, 2, 3, GTK_RESPONSE_CANCEL, GTK_RESPONSE_OK}) {
        const std::string idStr = std::to_string(id);
        if (adw_message_dialog_has_response(dialog, idStr.c_str())) {
            const char* lbl = adw_message_dialog_get_response_label(dialog, idStr.c_str());
            if (lbl && std::string(lbl).find(labelFragment) != std::string::npos) {
                return idStr;
            }
        }
    }
    return {};
}

void answerDialog(AdwMessageDialog* dialog, const std::string& responseId) {
    ASSERT_FALSE(responseId.empty());
    const xoj::util::GObjectSPtr<AdwMessageDialog> ref(dialog, xoj::util::ref);
    adw_message_dialog_response(ref.get(), responseId.c_str());
    gtk_window_destroy(GTK_WINDOW(ref.get()));
    pump();
}

void closeAllDialogs() {
    for (AdwMessageDialog* d: visibleDialogs()) {
        gtk_window_destroy(GTK_WINDOW(d));
    }
    while (GtkWindow* chooser = findFileChooser()) {
        gtk_window_close(chooser);
        pump();
    }
    pump();
}

class ExternalChangeGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        static int dirCounter = 0;
        dir = fs::temp_directory_path() / ("xopp_gtk_ext_change_" + std::to_string(++dirCounter));
        fs::remove_all(dir);
        fs::create_directories(dir);
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.ExternalChangeGtkTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));

        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        control->getSettings()->setLastSavePath(dir);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        control->getScheduler()->start();
        runMainLoop(80);
    }

    void TearDown() override {
        closeAllDialogs();
        if (control) {
            control->getScheduler()->stop();
            runMainLoop(30);
        }
        window.reset();
        runMainLoop(30);
        control.reset();
        if (app) {
            g_object_unref(app);
        }
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    void open(const fs::path& file) {
        const auto done = std::make_shared<bool>(false);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1,
                                                                             [done](bool) { *done = true; });
        ASSERT_TRUE(waitFor([&] { return *done; }));
    }

    void modifyDocument() {
        PageRef page = control->getDocument()->getPage(0);
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(2.0);
        stroke->addPoint(Point(10, 10));
        stroke->addPoint(Point(50, 50));
        Stroke* s = stroke.get();
        Layer* layer = page->getSelectedLayer();
        xoj::test::editDocument(*control, [&] { layer->addElement(std::move(stroke)); });
        control->getUndoRedoHandler()->addUndoAction(std::make_unique<InsertUndoAction>(page, layer, s));
    }

    bool saveAndWait() {
        const auto saved = std::make_shared<std::optional<bool>>();
        control->getDocumentSaver().save([saved](bool ok) { *saved = ok; });
        EXPECT_TRUE(waitFor([&] { return saved->has_value(); }));
        return saved->value_or(false);
    }

    fs::path dir;
    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

TEST_F(ExternalChangeGtkTest, unchangedAndTwoSavesInARowDoNotAsk) {
    const fs::path file = dir / "note.xopp";
    writeNotebook(file, 1);
    open(file);

    modifyDocument();
    EXPECT_TRUE(saveAndWait());
    EXPECT_EQ(findExternalChangeDialog(), nullptr);

    modifyDocument();
    EXPECT_TRUE(saveAndWait());
    EXPECT_EQ(findExternalChangeDialog(), nullptr);
}

TEST_F(ExternalChangeGtkTest, touchedOnlyFileDoesNotAsk) {
    const fs::path file = dir / "touched.xopp";
    writeNotebook(file, 1);
    open(file);

    bumpMtime(file, std::chrono::seconds(30));
    modifyDocument();
    EXPECT_TRUE(saveAndWait());
    EXPECT_EQ(findExternalChangeDialog(), nullptr);
}

TEST_F(ExternalChangeGtkTest, deletedFileSavesWithoutAsking) {
    const fs::path file = dir / "deleted.xopp";
    writeNotebook(file, 1);
    open(file);

    fs::remove(file);
    modifyDocument();
    EXPECT_TRUE(saveAndWait());
    EXPECT_EQ(findExternalChangeDialog(), nullptr);
    EXPECT_TRUE(fs::exists(file));
}

TEST_F(ExternalChangeGtkTest, backgroundWritersDoNotTriggerExternalChange) {
    const fs::path file = dir / "bg.xopp";
    writeNotebook(file, 1);
    open(file);
    modifyDocument();

    // Run autosave and preview generation on the worker/background
    auto* autosave = new AutosaveJob(control->getAutosave());
    control->getScheduler()->addJob(autosave, JOB_PRIORITY_NONE);
    autosave->unref();
    ASSERT_TRUE(waitFor([&] { return !control->getUndoRedoHandler()->isChangedAutosave(); }));
    SaveJob::updatePreview(control.get());

    EXPECT_TRUE(saveAndWait());
    EXPECT_EQ(findExternalChangeDialog(), nullptr);
}

TEST_F(ExternalChangeGtkTest, changedContentDifferentSizeAndSameSizeAskAndCancelLeavesUnsaved) {
    const fs::path file = dir / "conflict.xopp";
    writeNotebook(file, 1);
    open(file);
    modifyDocument();

    // 1. Different size external change
    writeNotebook(file, 3);
    bumpMtime(file, std::chrono::seconds(15));
    const std::string externalDifferentSize = bytesOf(file);

    const auto saved1 = std::make_shared<std::optional<bool>>();
    control->getDocumentSaver().save([saved1](bool ok) { *saved1 = ok; });
    ASSERT_TRUE(waitFor([&] { return findExternalChangeDialog() != nullptr; })) << "expected conflict dialog";

    AdwMessageDialog* dialog = findExternalChangeDialog();
    ASSERT_NE(dialog, nullptr);
    const char* body = adw_message_dialog_get_body(dialog);
    ASSERT_NE(body, nullptr);
    EXPECT_NE(std::string(body).find("conflict.xopp"), std::string::npos) << body;
    // Escape / close response must map to Cancel
    const std::string cancelId = findResponseIdByLabel(dialog, "Cancel");
    ASSERT_FALSE(cancelId.empty());
    EXPECT_STREQ(adw_message_dialog_get_close_response(dialog), cancelId.c_str());
    const std::string saveAsId = findResponseIdByLabel(dialog, "Save As");
    ASSERT_FALSE(saveAsId.empty());
    EXPECT_EQ(adw_message_dialog_get_response_appearance(dialog, saveAsId.c_str()), ADW_RESPONSE_SUGGESTED);
    EXPECT_STREQ(adw_message_dialog_get_default_response(dialog), saveAsId.c_str());

    answerDialog(dialog, cancelId);
    ASSERT_TRUE(waitFor([&] { return saved1->has_value(); }));
    EXPECT_EQ(*saved1, std::optional<bool>(false));
    EXPECT_TRUE(control->getUndoRedoHandler()->isChanged());
    EXPECT_EQ(bytesOf(file), externalDifferentSize);

    // 2. Exact same size external change (valid uncompressed XML notebook of identical byte length)
    const fs::path sameSizeFile = dir / "samesize.xopp";
    const std::string v1 = "<?xml version=\"1.0\"?><xournal creator=\"A\" fileversion=\"4\"><title>X</title>"
                           "<page width=\"300\" height=\"400\"><background type=\"solid\" color=\"#ffffffff\" "
                           "style=\"plain\"/><layer/></page></xournal>";
    const std::string v2 = "<?xml version=\"1.0\"?><xournal creator=\"B\" fileversion=\"4\"><title>Y</title>"
                           "<page width=\"300\" height=\"400\"><background type=\"solid\" color=\"#ffffffff\" "
                           "style=\"plain\"/><layer/></page></xournal>";
    ASSERT_EQ(v1.size(), v2.size());
    writeBytes(sameSizeFile, v1);
    open(sameSizeFile);
    modifyDocument();

    writeBytes(sameSizeFile, v2);
    bumpMtime(sameSizeFile, std::chrono::seconds(20));

    const auto saved2 = std::make_shared<std::optional<bool>>();
    control->getDocumentSaver().save([saved2](bool ok) { *saved2 = ok; });
    ASSERT_TRUE(waitFor([&] { return findExternalChangeDialog() != nullptr; }))
            << "expected conflict dialog for same-size content change";
    AdwMessageDialog* dialog2 = findExternalChangeDialog();
    answerDialog(dialog2, findResponseIdByLabel(dialog2, "Cancel"));
    ASSERT_TRUE(waitFor([&] { return saved2->has_value(); }));
    EXPECT_EQ(*saved2, std::optional<bool>(false));
    EXPECT_EQ(bytesOf(sameSizeFile), v2);
}

TEST_F(ExternalChangeGtkTest, overwriteKeepsBackupEvenWhenBackupSettingOffAndNextSaveDoesNotAsk) {
    const fs::path file = dir / "overwrite.xopp";
    const fs::path backup = dir / "overwrite (replaced).xopp";
    writeNotebook(file, 1);
    open(file);
    // Explicitly disable backup setting for this session
    control->getDocument()->lock();
    control->getDocument()->setCreateBackupOnSave(false);
    control->getDocument()->unlock();

    modifyDocument();
    writeNotebook(file, 4);
    bumpMtime(file, std::chrono::seconds(15));
    const std::string externalBytes = bytesOf(file);

    const auto saved = std::make_shared<std::optional<bool>>();
    control->getDocumentSaver().save([saved](bool ok) { *saved = ok; });
    ASSERT_TRUE(waitFor([&] { return findExternalChangeDialog() != nullptr; }));

    AdwMessageDialog* dialog = findExternalChangeDialog();
    answerDialog(dialog, findResponseIdByLabel(dialog, "Overwrite"));
    ASSERT_TRUE(waitFor([&] { return saved->has_value(); }));
    EXPECT_EQ(*saved, std::optional<bool>(true));
    EXPECT_FALSE(control->getUndoRedoHandler()->isChanged());
    ASSERT_TRUE(fs::exists(backup)) << "Overwrite must keep the external version";
    EXPECT_EQ(bytesOf(backup), externalBytes);
    EXPECT_NE(bytesOf(file), externalBytes);

    // The next save does not ask again, and its own backup is another file
    control->getDocument()->lock();
    control->getDocument()->setCreateBackupOnSave(true);
    control->getDocument()->unlock();
    modifyDocument();
    EXPECT_TRUE(saveAndWait());
    EXPECT_EQ(findExternalChangeDialog(), nullptr);
    ASSERT_TRUE(fs::exists(backup)) << "Only the user may throw the external version away";
    EXPECT_EQ(bytesOf(backup), externalBytes);

    // Overwriting another version keeps both
    modifyDocument();
    writeNotebook(file, 5);
    bumpMtime(file, std::chrono::seconds(30));
    const std::string secondBytes = bytesOf(file);
    saved->reset();
    control->getDocumentSaver().save([saved](bool ok) { *saved = ok; });
    ASSERT_TRUE(waitFor([&] { return findExternalChangeDialog() != nullptr; }));
    dialog = findExternalChangeDialog();
    answerDialog(dialog, findResponseIdByLabel(dialog, "Overwrite"));
    ASSERT_TRUE(waitFor([&] { return saved->has_value(); }));
    EXPECT_EQ(bytesOf(backup), externalBytes);
    EXPECT_EQ(bytesOf(dir / "overwrite (replaced 2).xopp"), secondBytes);
}

TEST_F(ExternalChangeGtkTest, saveAsAnswerOpensChooserAndSaveAsToNewNameDoesNotAskTwice) {
    const fs::path file = dir / "orig.xopp";
    const fs::path other = dir / "copy.xopp";
    writeNotebook(file, 1);
    writeNotebook(other, 2);
    open(file);
    modifyDocument();

    writeNotebook(file, 3);
    bumpMtime(file, std::chrono::seconds(15));
    const std::string externalBytes = bytesOf(file);

    const auto saved = std::make_shared<std::optional<bool>>();
    control->getDocumentSaver().save([saved](bool ok) { *saved = ok; });
    ASSERT_TRUE(waitFor([&] { return findExternalChangeDialog() != nullptr; }));

    AdwMessageDialog* dialog = findExternalChangeDialog();
    answerDialog(dialog, findResponseIdByLabel(dialog, "Save As"));
    ASSERT_TRUE(waitFor([&] { return findFileChooser() != nullptr; })) << "Save As should open the file chooser";
    gtk_window_close(findFileChooser());
    ASSERT_TRUE(waitFor([&] { return saved->has_value(); }));
    EXPECT_EQ(*saved, std::optional<bool>(false));
    EXPECT_EQ(bytesOf(file), externalBytes);

    // Direct SaveJob with saveAs target (already confirmed by file chooser) must not ask again
    const auto savedAs = std::make_shared<std::optional<bool>>();
    auto* job = new SaveJob(control.get(), [savedAs](bool ok) { *savedAs = ok; }, other);
    control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    ASSERT_TRUE(waitFor([&] { return savedAs->has_value(); }));
    EXPECT_EQ(*savedAs, std::optional<bool>(true));
    EXPECT_EQ(findExternalChangeDialog(), nullptr);
    EXPECT_EQ(bytesOf(file), externalBytes);
}

#ifndef _WIN32
TEST_F(ExternalChangeGtkTest, changeBetweenCheckAndReplaceAsksAndLeavesTargetUntouched) {
    const fs::path file = dir / "race.xopp";
    writeNotebook(file, 1);
    open(file);
    modifyDocument();

    // Hold SaveJob mid-write on its temporary file, then modify `file` before replaceFile runs
    const fs::path temp = Util::siblingFile(file, "", ".tmp");
    ASSERT_EQ(mkfifo(temp.c_str(), 0600), 0);

    const auto saved = std::make_shared<std::optional<bool>>();
    control->getDocumentSaver().save([saved](bool ok) { *saved = ok; });
    g_usleep(250000);

    std::string externalBytes;
    std::thread modifier([&] {
        // Modify the target while SaveJob is blocked writing `temp`
        writeNotebook(file, 5);
        bumpMtime(file, std::chrono::seconds(25));
        externalBytes = bytesOf(file);

        // Lets the job go on. From here on the temporary file is the job's: it may be gone already
        const int reader = ::open(temp.c_str(), O_RDONLY);
        char buf[4096];
        while (::read(reader, buf, sizeof(buf)) > 0) {}
        ::close(reader);
    });

    const bool sawDialog = waitFor([&] { return findExternalChangeDialog() != nullptr; });
    modifier.join();
    ASSERT_TRUE(sawDialog) << "expected conflict dialog when file changed between check and replace";

    EXPECT_EQ(bytesOf(file), externalBytes) << "target must not be overwritten";
    EXPECT_FALSE(fs::exists(temp)) << "temp file must be cleaned up";

    AdwMessageDialog* dialog = findExternalChangeDialog();
    answerDialog(dialog, findResponseIdByLabel(dialog, "Cancel"));
    ASSERT_TRUE(waitFor([&] { return saved->has_value(); }));
    EXPECT_EQ(*saved, std::optional<bool>(false));
    EXPECT_EQ(bytesOf(file), externalBytes);
}
#endif

TEST_F(ExternalChangeGtkTest, closeAndQuitWithEachAnswer) {
    const fs::path file = dir / "closing.xopp";
    const fs::path backup = dir / "closing (replaced).xopp";
    writeNotebook(file, 1);
    open(file);
    modifyDocument();

    writeNotebook(file, 3);
    bumpMtime(file, std::chrono::seconds(15));
    const std::string externalBytes = bytesOf(file);

    // 1. Close -> Save -> Escape/close dialog (Cancel) aborts close
    const auto closed1 = std::make_shared<std::optional<bool>>();
    control->getDocumentCloser().close([closed1](bool ok) { *closed1 = ok; }, true, true);
    ASSERT_TRUE(waitFor([&] { return visibleDialogs().size() == 1U; }));
    answerDialog(visibleDialogs().front(), "1");  // Save
    ASSERT_TRUE(waitFor([&] { return findExternalChangeDialog() != nullptr; }));
    gtk_window_close(GTK_WINDOW(findExternalChangeDialog()));
    ASSERT_TRUE(waitFor([&] { return closed1->has_value(); }));
    EXPECT_EQ(*closed1, std::optional<bool>(false));
    EXPECT_GT(control->getDocument()->getPageCount(), 0U);
    EXPECT_EQ(bytesOf(file), externalBytes);

    // 2. Close -> Save -> Save As... -> cancel chooser aborts close
    const auto closed2 = std::make_shared<std::optional<bool>>();
    control->getDocumentCloser().close([closed2](bool ok) { *closed2 = ok; }, true, true);
    ASSERT_TRUE(waitFor([&] { return visibleDialogs().size() == 1U; }));
    answerDialog(visibleDialogs().front(), "1");  // Save
    ASSERT_TRUE(waitFor([&] { return findExternalChangeDialog() != nullptr; }));
    AdwMessageDialog* d2 = findExternalChangeDialog();
    answerDialog(d2, findResponseIdByLabel(d2, "Save As"));
    ASSERT_TRUE(waitFor([&] { return findFileChooser() != nullptr; }));
    gtk_window_close(findFileChooser());
    ASSERT_TRUE(waitFor([&] { return closed2->has_value(); }));
    EXPECT_EQ(*closed2, std::optional<bool>(false));
    EXPECT_GT(control->getDocument()->getPageCount(), 0U);

    // 3. Quit -> Save -> Overwrite saves, backs up external version, and closes document
    control->quit();
    ASSERT_TRUE(waitFor([&] { return visibleDialogs().size() == 1U; }));
    answerDialog(visibleDialogs().front(), "1");  // Save
    ASSERT_TRUE(waitFor([&] { return findExternalChangeDialog() != nullptr; }));
    AdwMessageDialog* d3 = findExternalChangeDialog();
    answerDialog(d3, findResponseIdByLabel(d3, "Overwrite"));
    ASSERT_TRUE(waitFor([&] { return control->getDocument()->getPageCount() == 0U; }));
    ASSERT_TRUE(fs::exists(backup));
    EXPECT_EQ(bytesOf(backup), externalBytes);
    EXPECT_NE(bytesOf(file), externalBytes);
}

TEST_F(ExternalChangeGtkTest, twoWindowsWithSameFileSecondAsks) {
    const fs::path file = dir / "shared.xopp";
    writeNotebook(file, 1);
    open(file);

    // Second window opening the same file
    auto control2 = std::make_unique<Control>(G_APPLICATION(app), &paths);
    control2->getSettings()->setAutosaveEnabled(false);
    auto window2 = std::make_unique<MainWindow>(&paths, control2.get(), app);
    control2->initWindow(window2.get(), true);
    window2->populate(&paths);
    window2->show(nullptr);
    control2->getScheduler()->start();

    const auto loaded2 = std::make_shared<bool>(false);
    control2->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1,
                                                                          [loaded2](bool) { *loaded2 = true; });
    ASSERT_TRUE(waitFor([&] { return *loaded2; }));

    // Window 1 edits and saves first
    modifyDocument();
    EXPECT_TRUE(saveAndWait());
    bumpMtime(file, std::chrono::seconds(10));  // ensure distinct mtime even within one coarse filesystem tick

    // Window 2 edits and saves -> must ask
    PageRef page2 = control2->getDocument()->getPage(0);
    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(2.0);
    stroke->addPoint(Point(20, 20));
    stroke->addPoint(Point(60, 60));
    Stroke* s = stroke.get();
    Layer* layer2 = page2->getSelectedLayer();
    xoj::test::editDocument(*control2, [&] { layer2->addElement(std::move(stroke)); });
    control2->getUndoRedoHandler()->addUndoAction(std::make_unique<InsertUndoAction>(page2, layer2, s));

    const auto saved2 = std::make_shared<std::optional<bool>>();
    control2->getDocumentSaver().save([saved2](bool ok) { *saved2 = ok; });
    ASSERT_TRUE(waitFor([&] { return findExternalChangeDialog() != nullptr; }));
    AdwMessageDialog* d = findExternalChangeDialog();
    answerDialog(d, findResponseIdByLabel(d, "Cancel"));
    ASSERT_TRUE(waitFor([&] { return saved2->has_value(); }));
    EXPECT_EQ(*saved2, std::optional<bool>(false));

    control2->getScheduler()->stop();
    runMainLoop(30);
    window2.reset();
    runMainLoop(30);
    control2.reset();
}

#ifndef _WIN32
TEST_F(ExternalChangeGtkTest, symlinkTracksTargetAndOverwritePreservesSymlinkAndBackup) {
    const fs::path realFile = dir / "real.xopp";
    const fs::path linkFile = dir / "link.xopp";
    const fs::path backup = dir / "link (replaced).xopp";
    writeNotebook(realFile, 1);
    std::error_code ec;
    fs::create_symlink(realFile.filename(), linkFile, ec);
    if (ec) {
        GTEST_SKIP() << "no symlinks here: " << ec.message();
    }

    open(linkFile);
    modifyDocument();

    writeNotebook(realFile, 3);
    bumpMtime(realFile, std::chrono::seconds(15));
    const std::string externalBytes = bytesOf(realFile);

    const auto saved = std::make_shared<std::optional<bool>>();
    control->getDocumentSaver().save([saved](bool ok) { *saved = ok; });
    ASSERT_TRUE(waitFor([&] { return findExternalChangeDialog() != nullptr; }));
    AdwMessageDialog* d = findExternalChangeDialog();
    answerDialog(d, findResponseIdByLabel(d, "Overwrite"));
    ASSERT_TRUE(waitFor([&] { return saved->has_value(); }));
    EXPECT_EQ(*saved, std::optional<bool>(true));
    EXPECT_TRUE(fs::is_symlink(linkFile));
    ASSERT_TRUE(fs::exists(backup));
    EXPECT_EQ(bytesOf(backup), externalBytes);
    EXPECT_NE(bytesOf(realFile), externalBytes);
}
#endif

TEST_F(ExternalChangeGtkTest, restoredWorkDoesNotFalsePromptAndDetectsPostRestoreChange) {
    const fs::path docFile = dir / "restored.xopp";
    const fs::path autosaveFile = dir / ".restored.autosave.xopp";
    writeNotebook(docFile, 1);
    writeNotebook(autosaveFile, 2);

    const auto restored = std::make_shared<bool>(false);
    control->getWorkRecovery().restoreWork({{autosaveFile}, docFile, std::nullopt},
                                           [restored](RestoredWork* failed) { *restored = !failed; });
    ASSERT_TRUE(waitFor([&] { return *restored; }));

    // Unchanged after restore -> saves cleanly without asking
    EXPECT_TRUE(saveAndWait());
    EXPECT_EQ(findExternalChangeDialog(), nullptr);

    // Now restore again, then modify docFile externally AFTER restore -> must ask
    writeNotebook(autosaveFile, 2);
    const auto restored2 = std::make_shared<bool>(false);
    control->getWorkRecovery().restoreWork({{autosaveFile}, docFile, std::nullopt},
                                           [restored2](RestoredWork* failed) { *restored2 = !failed; });
    ASSERT_TRUE(waitFor([&] { return *restored2; }));

    writeNotebook(docFile, 4);
    bumpMtime(docFile, std::chrono::seconds(20));
    const std::string externalBytes = bytesOf(docFile);

    const auto saved = std::make_shared<std::optional<bool>>();
    control->getDocumentSaver().save([saved](bool ok) { *saved = ok; });
    ASSERT_TRUE(waitFor([&] { return findExternalChangeDialog() != nullptr; }));
    AdwMessageDialog* d = findExternalChangeDialog();
    answerDialog(d, findResponseIdByLabel(d, "Cancel"));
    ASSERT_TRUE(waitFor([&] { return saved->has_value(); }));
    EXPECT_EQ(*saved, std::optional<bool>(false));
    EXPECT_EQ(bytesOf(docFile), externalBytes);
}

}  // namespace
