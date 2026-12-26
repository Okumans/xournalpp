#include "Control.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>       // for size_t
#include <cstring>       // for max
#include <exception>     // for exce...
#include <functional>    // for bind
#include <iterator>      // for end
#include <limits>        // for numeric_limits
#include <memory>        // for make...
#include <mutex>         // for lock_guard
#include <optional>      // for opti...
#include <regex>         // for regex
#include <shared_mutex>  // for shared_lock
#include <string>        // for string
#include <utility>       // for move
#include <vector>        // for vector

#if defined(__unix__) || defined(__APPLE__)
#include <sys/resource.h>
#endif

#include "control/AudioController.h"                // for Audi...
#include "control/ClipboardHandler.h"               // for Clip...
#include "control/CompassController.h"              // for Comp...
#include "control/LatexController.h"                // for Late...
#include "control/LinkFollower.h"                   // for LinkFollower
#include "control/NavigationHistory.h"              // for Navi...
#include "control/RecentManager.h"                  // for Rece...
#include "control/ScrollHandler.h"                  // for Scro...
#include "control/SetsquareController.h"            // for Sets...
#include "control/Tool.h"                           // for Tool
#include "control/ToolHandler.h"                    // for Tool...
#include "control/actions/ActionDatabase.h"         // for Acti...
#include "control/canvastool/CanvasTool.h"          // for CanvasTool
#include "control/canvastool/CanvasToolRegistry.h"  // for CanvasToolRegistry
#include "control/commands/CommandRegistry.h"       // for CommandRegistry
#include "control/commands/PlaceholderRegistry.h"   // for PlaceholderRegistry
#include "control/events/AppEvents.h"               // for AppEvents
#include "control/events/DocumentEventSource.h"     // for DocumentEventSource
#include "control/exportformat/ExportFormat.h"      // for ExportFormat
#include "control/jobs/AutosaveJob.h"               // for Auto...
#include "control/jobs/BaseExportJob.h"             // for Base...
#include "control/jobs/CustomExportJob.h"           // for Cust...
#include "control/jobs/ExportParameters.h"          // for Cust...
#include "control/jobs/PdfExportJob.h"              // for PdfE...
#include "control/jobs/SaveJob.h"                   // for SaveJob
#include "control/jobs/Scheduler.h"                 // for JOB_...
#include "control/jobs/XournalScheduler.h"          // for Xour...
#include "control/layer/LayerController.h"          // for Laye...
#include "control/pagetype/PageTypeHandler.h"       // for Page...
#include "control/settings/ButtonConfig.h"          // for Butt...
#include "control/settings/MetadataManager.h"       // for Meta...
#include "control/settings/PageTemplateSettings.h"  // for Page...
#include "control/settings/Settings.h"
#include "control/settings/SettingsEnums.h"  // for Button
#include "control/settings/ThemePreset.h"
#include "control/settings/ViewModes.h"           // for ViewM..
#include "control/stylebar/StyleBarController.h"  // for StyleBarController
#include "control/tools/EditSelectionContents.h"  // for SelectedElement
#include "control/tools/TextEditor.h"             // for Text...
#include "control/xojfile/LoadHandler.h"          // for Load...
#include "control/zoom/ZoomControl.h"             // for Zoom...
#include "gui/Layout.h"                           // for Layout
#include "gui/MainWindow.h"                       // for Main...
#include "gui/PageView.h"                         // for XojP...
#include "gui/PdfFloatingToolbox.h"               // for PdfF...
#include "gui/SearchBar.h"                        // for Sear...
#include "gui/StatusLine.h"
#include "gui/ThemeAccent.h"                            // for Sett...
#include "gui/XournalView.h"                            // for Xour...
#include "gui/XournalppCursor.h"                        // for Xour...
#include "gui/dialog/AboutDialog.h"                     // for Abou...
#include "gui/dialog/ExportDialog.h"                    // for ExportDialog
#include "gui/dialog/GotoDialog.h"                      // for Goto...
#include "gui/dialog/ImportPdfPagesDialog.h"            // for ImportPdfPagesDialog
#include "gui/dialog/PageTemplateDialog.h"              // for Page...
#include "gui/dialog/PageTransformDialog.h"             // for PageTransformDialog
#include "gui/dialog/SelectBackgroundColorDialog.h"     // for Sele...
#include "gui/dialog/SelectOpacityDialog.h"             // for Opac...
#include "gui/dialog/SettingsDialog.h"                  // for Sett...
#include "gui/dialog/XojOpenDlg.h"                      // for XojO...
#include "gui/dialog/XojSaveDlg.h"                      // for XojS...
#include "gui/inputdevices/CompassInputHandler.h"       // for Comp...
#include "gui/inputdevices/GeometryToolInputHandler.h"  // for Geom...
#include "gui/inputdevices/HandRecognition.h"           // for Hand...
#include "gui/inputdevices/SetsquareInputHandler.h"     // for Sets...
#include "gui/menus/menubar/Menubar.h"                  // for Menubar
#include "gui/sidebar/Sidebar.h"                        // for Sidebar
#include "gui/toolbarMenubar/SizeOrFontItem.h"          // for setTextEditing
#include "gui/toolbarMenubar/ToolMenuHandler.h"         // for Tool...
#include "gui/toolbarMenubar/model/ToolbarData.h"       // for Tool...
#include "gui/toolbarMenubar/model/ToolbarModel.h"      // for Tool...
#include "model/BackgroundImage.h"                      // for Back...
#include "model/Compass.h"                              // for Comp...
#include "model/Document.h"                             // for Docu...
#include "model/DocumentChangeType.h"                   // for DOCU...
#include "model/DocumentListener.h"                     // for Docu...
#include "model/Element.h"                              // for Element
#include "model/Font.h"                                 // for XojFont
#include "model/Image.h"                                // for Image
#include "model/Layer.h"                                // for Layer
#include "model/LineStyle.h"                            // for Line...
#include "model/Link.h"                                 // for Link
#include "model/PageTransform.h"                        // for PageChange
#include "model/PageType.h"                             // for Page...
#include "model/Setsquare.h"                            // for Sets...
#include "model/Shape.h"                                // for Shape
#include "model/ShapeBinding.h"                         // for rerouteBindings, LayerBindingTargets
#include "model/ShapeIds.h"                             // for remapIds
#include "model/Stroke.h"                               // for Stroke
#include "model/StrokeStyle.h"                          // for Stro...
#include "model/TexImage.h"                             // for TexI...
#include "model/Text.h"                                 // for Text
#include "model/XojPage.h"                              // for XojPage
#include "pdf/base/PdfDocumentEditor.h"                 // for PdfDocumentEditor
#include "pdf/base/XojPdfPage.h"                        // for XojP...
#include "plugin/PluginController.h"                    // for Plug...
#include "settings/RecolorParameters.h"                 // for RecolorParameters
#include "undo/AddUndoAction.h"                         // for AddU...
#include "undo/EmergencySaveRestore.h"                  // for Emer...
#include "undo/GroupUndoAction.h"                       // for GroupUndoAction
#include "undo/InsertDeletePageUndoAction.h"            // for Inse...
#include "undo/InsertUndoAction.h"                      // for Inse...
#include "undo/MovePagesUndoAction.h"                   // for MovePagesUndoAction
#include "undo/MoveSelectionToLayerUndoAction.h"        // for Move...
#include "undo/PageBackgroundColorUndoAction.h"         // for PageBackgroundColorUndoAction
#include "undo/PdfEditUndoAction.h"                     // for PdfEditUndoAction
#include "undo/TransformPagesUndoAction.h"              // for TransformPagesUndoAction
#include "undo/UndoAction.h"                            // for Undo...
#include "util/Assert.h"                                // for xoj_assert
#include "util/Color.h"                                 // for oper...
#include "util/FileFingerprint.h"                       // for FileFingerprint
#include "util/PathUtil.h"                              // for clea...
#include "util/PlaceholderString.h"                     // for Plac...
#include "util/PopupWindowWrapper.h"                    // for PopupWindowWrapper
#include "util/ShippedFonts.h"                          // for fontMap
#include "util/Stacktrace.h"                            // for Stac...
#include "util/StringUtils.h"                           // for char_cast
#include "util/Util.h"                                  // for exec...
#include "util/XojMsgBox.h"                             // for XojM...
#include "util/glib_casts.h"                            // for wrap_v
#include "util/i18n.h"                                  // for _, FS
#include "util/raii/CStringWrapper.h"                   // for OwnedCString
#include "util/raii/GLibGuards.h"                       // for GErrorGuard
#include "util/raii/GObjectSPtr.h"                      // for GObjectSPtr
#include "util/safe_casts.h"                            // for as_unsigned
#include "util/serializing/InputStreamException.h"      // for Inpu...
#include "util/serializing/ObjectInputStream.h"         // for Obje...
#include "view/CompassView.h"                           // for Comp...
#include "view/SetsquareView.h"                         // for Sets...
#include "view/overlays/OverlayView.h"                  // for Over...

#include "CrashHandler.h"                    // for emer...
#include "PageBackgroundChangeController.h"  // for Page...
#include "PrintHandler.h"                    // for print
#include "UndoRedoController.h"              // for Undo...
#include "config-dev.h"                      // for SETT...
#include "config.h"                          // for PROJ...

using std::string;

namespace {

auto getPeakRssKiBForBenchmark() -> std::optional<long> {
#if defined(__unix__) || defined(__APPLE__)
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return std::nullopt;
    }
#if defined(__APPLE__)
    return usage.ru_maxrss / 1024;
#else
    return usage.ru_maxrss;
#endif
#else
    return std::nullopt;
#endif
}

}  // namespace

Control::Control(GApplication* gtkApp, GladeSearchpath* gladeSearchPath):
        gtkApp(gtkApp),
        postponedAutosave([this] { return this->win && this->win->getXournal()->hasActiveInput(); },
                          [this] { startAutosave(); }),
        autosaveRecord(Util::getStateSubfolder("autosaves")),
        workRecovery(std::make_unique<WorkRecovery>(this, Util::getStateSubfolder("autosaves"))) {
    // Before any widget is made, so that every font list offers the shipped fonts from the start
    xoj::fonts::fontMap();

    this->styleBarController = std::make_unique<xoj::stylebar::StyleBarController>(this);
    this->events = std::make_unique<xoj::events::AppEvents>(
            xoj::events::AppEvents::Host{[this] { return this->isBlocked(); },
                                         [this](std::function<void()> fn) { this->runWhenUnblocked(std::move(fn)); },
                                         [this] { return this->win && this->win->getXournal()->hasActiveInput(); }});
    this->undoRedo = new UndoRedoHandler(this);
    this->undoRedo->addUndoRedoListener(this);
    this->boundArrows = this->undoRedo->addPostActionListener([this](const std::vector<PageRef>& pages) {
        if (!this->doc) {
            return;
        }
        for (const PageRef& page: pages) {
            if (!page) {
                continue;
            }
            Range changed;
            {
                std::unique_lock<Document> lock(*this->doc);
                if (this->doc->indexOf(page) == npos) {
                    continue;
                }
                for (Layer* layer: page->getLayers()) {
                    if (!layer) {
                        continue;
                    }
                    const xoj::shape::LayerBindingTargets targets(*layer);
                    changed = changed.unite(xoj::shape::rerouteBindings(*layer, targets));
                }
            }
            if (changed.isValid()) {
                page->fireRangeChanged(changed);
            }
        }
    });
    // Every change with an undo step is noted here, without a line in the step itself
    this->editNotes = this->undoRedo->addPostActionListener([this](const std::vector<PageRef>& pages) {
        for (const PageRef& page: pages) {
            this->events->noteEdited(page);
        }
    });

    this->gladeSearchPath = gladeSearchPath;

    this->metadata = new MetadataManager();
    this->cursor = new XournalppCursor(this);

    auto name = Util::getConfigFileWithFallback(SETTINGS_XML_FILE);
    auto saveName = Util::getConfigFile(SETTINGS_XML_FILE);

    if (name != saveName) {
        this->settings = new Settings(std::move(saveName), std::move(name));
    } else {
        this->settings = new Settings(std::move(name));
    }
    this->settings->load();
    this->loadPaletteFromSettings();

    this->pageTypes = new PageTypeHandler(gladeSearchPath);

    this->scrollHandler = new ScrollHandler(this);

    this->scheduler = new XournalScheduler();

    this->doc = new Document(this);
    this->documentEvents = std::make_unique<xoj::events::DocumentEventSource>(*this->events, *this->doc);
    this->documentEvents->registerListener(this);

    // for crashhandling
    setEmergencyDocument(this->doc);


    this->zoom = new ZoomControl();

    this->toolHandler = new ToolHandler(this, this->settings);
    this->toolHandler->loadState();
    this->toolHandler->loadButtonSettings();

    /**
     * This is needed to update the previews
     */
    this->changeTimout = g_timeout_add_seconds(5, xoj::util::wrap_v<checkChangedDocument>, this);

    this->pageBackgroundChangeController = std::make_unique<PageBackgroundChangeController>(this);

    this->layerController = new LayerController(this);
    this->layerController->registerListener(this);

    this->commands = std::make_unique<CommandRegistry>([this]() { endGesturesHoldingElements(); });
    this->placeholders = std::make_unique<PlaceholderRegistry>();
    this->pluginController = new PluginController(this);
    this->pluginController->registerToolbar();
}

Control::~Control() {
    aliveFlag.invalidate();
    this->events->close();
    if (fontDialogCancellable) {
        g_cancellable_cancel(fontDialogCancellable.get());
        fontDialogCancellable.reset();
    }
    if (colorDialogCancellable) {
        g_cancellable_cancel(colorDialogCancellable.get());
        colorDialogCancellable.reset();
    }
    if (latexRecolorCancellable) {
        g_cancellable_cancel(latexRecolorCancellable.get());
        latexRecolorCancellable.reset();
    }
    cancelPrintSession();
    detachStatusLine();
    g_source_remove(this->changeTimout);
    this->enableAutosave(false);

    // Waits for the running jobs: an autosave among them would write its file again after it was deleted
    this->scheduler->stop();
    deleteLastAutosaveFile();
    this->changedPages.clear();  // can be removed, will be done by implicit destructor

    delete this->pluginController;
    this->pluginController = nullptr;
    delete this->clipboardHandler;
    this->clipboardHandler = nullptr;
    delete this->undoRedo;
    this->undoRedo = nullptr;
    delete this->settings;
    this->settings = nullptr;
    delete this->toolHandler;
    this->toolHandler = nullptr;
    delete this->sidebar;
    this->sidebar = nullptr;

    setEmergencyDocument(nullptr);
    delete this->doc;
    this->doc = nullptr;
    delete this->searchBar;
    this->searchBar = nullptr;
    delete this->scrollHandler;
    this->scrollHandler = nullptr;
    delete this->pageTypes;
    this->pageTypes = nullptr;
    delete this->metadata;
    this->metadata = nullptr;
    delete this->cursor;
    this->cursor = nullptr;
    delete this->zoom;
    this->zoom = nullptr;
    delete this->scheduler;
    this->scheduler = nullptr;
    delete this->layerController;
    this->layerController = nullptr;
    this->win = nullptr;
}

struct Control::MissingPdfData {
    bool wasPdfAttached;
    fs::path missingFileName;
};

auto Control::chooseAutosaveFile(const fs::path& document) -> fs::path {
    {
        std::lock_guard lock(this->autosaveFileMutex);
        if (const auto& last = this->autosaveRecord.getWork(); last && last->document == document) {
            return last->autosave;
        }
    }
    fs::path base = document.empty() ? Util::getAutosaveFilepath() : document;
    Util::clearExtensions(base);
    // What is there already is not ours: left behind by a killed program, or of another one which is running
    for (int i = 1;; ++i) {
        const auto suffix = i == 1 ? std::string(".autosave.xopp") : ".autosave-" + std::to_string(i) + ".xopp";
        auto file = Util::siblingFile(base, document.empty() ? "" : ".", suffix);
        if (std::error_code ec; !fs::exists(file, ec)) {
            return file;
        }
    }
}

void Control::announceAutosave(const AutosaveRecord::Work& work) {
    std::lock_guard lock(this->autosaveFileMutex);
    if (!this->autosaveRecord.getWork()) {
        this->autosaveRecord.write(work);
        updateEmergencyRecord();
    }
    // Else the last autosave stays the one to restore until this one is complete
}

void Control::setLastAutosaveFile(const AutosaveRecord::Work& work, uint64_t contentId) {
    std::lock_guard lock(this->autosaveFileMutex);
    const auto last = this->autosaveRecord.getWork();
    if (last != work || !this->autosaveRecord.isStored()) {
        this->autosaveRecord.write(work);
        updateEmergencyRecord();
    }
    if (last && last->autosave != work.autosave) {
        deleteAutosaveFile(last->autosave);
    }
    this->autosavedContent = contentId;
    this->autosaveIsNews = true;
}

void Control::autosaveFinished(uint64_t contentId, UndoRedoHandler::StateId state) {
    bool isStored = false;
    {
        std::lock_guard lock(this->autosaveFileMutex);
        if (!this->autosaveIsNews || this->autosavedContent != contentId) {
            return;  // It is deleted already
        }
        this->autosaveIsNews = false;
        isStored = this->autosaveRecord.isStored();
    }
    this->doc->lock_shared();
    const bool documentReplaced = this->doc->getContentId() != contentId;
    this->doc->unlock_shared();
    if (documentReplaced) {
        deleteLastAutosaveFile();
        return;
    }
    if (!this->undoRedo->isChanged()) {
        // Saved in the meantime, or everything was undone
        deleteLastAutosaveFile();
        this->undoRedo->documentAutosaved(this->undoRedo->captureState());
        return;
    }
    this->undoRedo->documentAutosaved(state);
    if (isStored) {
        removeRestoredWork();
    }
}

void Control::deleteLastAutosaveFile() {
    std::lock_guard lock(this->autosaveFileMutex);
    if (const auto last = this->autosaveRecord.getWork()) {
        deleteAutosaveFile(last->autosave);
    }
    // Also if the file could not be deleted: it is not wanted anymore
    this->autosaveRecord.clear();
    this->autosaveIsNews = false;
    updateEmergencyRecord();
}

void Control::deleteAutosaveFile(const fs::path& file) {
    std::error_code ec;
    if (!fs::remove(file, ec) && ec) {
        auto msg = FS(_F("Could not remove old autosave file \"{1}\": {2}") % Util::toDisplayName(file) % ec.message());
        aliveFlag.post([msg, this]() { XojMsgBox::showErrorToUser(getGtkWindow(), msg); });
    }
}

void Control::updateEmergencyRecord() {
    const auto& own = this->autosaveRecord.getId();
    setEmergencyRecord(own.empty() ? this->restoredRecordId : own);
}

auto Control::checkChangedDocument(Control* control) -> bool {
    if (!control->doc->try_lock_shared()) {
        // call again later
        return true;
    }
    for (auto const& page: control->changedPages) {
        auto p = control->doc->indexOf(page);
        if (p != npos) {
            for (DocumentListener* dl: control->changedDocumentListeners) {
                dl->pageChanged(p);
            }
        }
    }
    control->changedPages.clear();
    control->doc->unlock_shared();

    // Call again
    return true;
}

void Control::saveSettings() {
    this->toolHandler->saveState();

    if (this->win) {
        gint width = gtk_widget_get_width(GTK_WIDGET(getGtkWindow()));
        gint height = gtk_widget_get_height(GTK_WIDGET(getGtkWindow()));

        // Sizes are 0 when the window was never realized/mapped: do not persist a degenerate size
        if (!this->win->isMaximized() && width > 0 && height > 0) {
            this->settings->setMainWndSize(width, height);
        }
        this->settings->setMainWndMaximized(this->win->isMaximized());
    }

    if (this->settings) {
        this->settings->flush();
    }
}

void Control::initWindow(MainWindow* win, bool disableAudio) {
    this->win = win;

#ifdef ENABLE_AUDIO
    if (!(disableAudio || this->settings->isAudioDisabled())) {
        try {
            this->audioController = std::make_unique<AudioController>(*this->settings, *this);
        } catch (const std::exception& e) {
            XojMsgBox::showErrorToUser(
                    GTK_WINDOW(win->getWindow()),
                    FS(_F("Initialization of audio devices failed. You can disable audio support in Settings->Audio") %
                       e.what()));
        }
    }
#endif

    this->actionDB = std::make_unique<ActionDatabase>(this);
    this->settingsSubscription =
            this->settings->onChange(SettingsGroup::Autosave | SettingsGroup::WindowTitle | SettingsGroup::Cursor |
                                             SettingsGroup::Input | SettingsGroup::PagePairs,
                                     [this](SettingsGroup changed) { onSettingsChanged(changed); });
    this->navHistory = std::make_unique<NavigationHistory>(this);

    selectTool(toolHandler->getToolType());
    this->sidebar = new Sidebar(win, this);

    XojMsgBox::setDefaultWindow(getGtkWindow());

    updatePageNumbers(0, npos);

    // toolHandler->eraserTypeChanged();

    this->searchBar = new SearchBar(this);

    if (settings->isPresentationMode()) {
        setViewPresentationMode(true);
    } else if (settings->isViewFixedRows()) {
        setViewRows(settings->getViewRows());
    } else {
        setViewColumns(settings->getViewColumns());
    }

    setViewLayoutVert(settings->getViewLayoutVert());
    setViewLayoutR2L(settings->getViewLayoutR2L());
    setViewLayoutB2T(settings->getViewLayoutB2T());

    setViewPairedPages(settings->isShowPairedPages());

    toolLineStyleChanged();

    this->clipboardHandler = new ClipboardHandler(this, win->getXournal()->getWidget());
    this->statusLine = std::make_unique<StatusLine>(*this, *win);

    this->enableAutosave(settings->isAutosaveEnabled());
}

void Control::detachStatusLine() { this->statusLine.reset(); }

void Control::detachWindow() {
    if (fontDialogCancellable) {
        g_cancellable_cancel(fontDialogCancellable.get());
        fontDialogCancellable.reset();
    }
    if (colorDialogCancellable) {
        g_cancellable_cancel(colorDialogCancellable.get());
        colorDialogCancellable.reset();
    }
    if (latexRecolorCancellable) {
        g_cancellable_cancel(latexRecolorCancellable.get());
        latexRecolorCancellable.reset();
    }
    cancelPrintSession();
    detachStatusLine();
    settingsSubscription.reset();
    delete this->sidebar;
    this->sidebar = nullptr;
    delete this->searchBar;
    this->searchBar = nullptr;
    this->statusbar = nullptr;
    this->lbState = nullptr;
    this->pgState = nullptr;
    commands->detachWindow();
    this->isWindowShown = false;
    this->win = nullptr;
}

void Control::runWhenWindowIsShown(std::function<void()> fn) {
    if (isWindowShown) {
        fn();
    } else {
        waitingForWindow.push_back(std::move(fn));
    }
}

void Control::windowShown() {
    isWindowShown = true;
    for (auto& fn: std::exchange(this->waitingForWindow, {})) {
        fn();
    }
}

void Control::restoreWork(RestoredWork work, std::function<void(RestoredWork*)> callback) {
    // Shared: a std::function has to be copyable
    auto shared = std::make_shared<RestoredWork>(std::move(work));
    this->close([this, shared, callback = std::move(callback)](bool closed) {
        if (!closed) {
            return;
        }
        openXoppFile(
                shared->files.front(), -1,
                [this, shared, callback](bool loaded) {
                    if (loaded) {
                        finishRestore(std::move(*shared));
                    }
                    callback(loaded ? nullptr : shared.get());
                },
                shared->document);
    });
}

void Control::finishRestore(RestoredWork work) {
    this->doc->lock();
    this->doc->setFilepath(work.document);
    this->doc->unlock();

    // Marks the document as changed
    this->undoRedo->addUndoAction(std::make_unique<EmergencySaveRestore>());

    // The files stay until the document is saved, autosaved or discarded: before that, a power cut would lose it
    {
        std::lock_guard lock(this->autosaveFileMutex);
        this->restoredRecordId = work.record ? work.record->getId() : "";
        updateEmergencyRecord();
    }
    this->restoredWork = std::move(work);
    this->restoredWorkDiscarded = false;
}

void Control::removeRestoredWork(const fs::path& savedTo) {
    if (!this->restoredWork) {
        return;
    }
    const auto error = this->restoredWork->discard(savedTo);
    releaseRestoredWork();
    if (!error.empty()) {
        XojMsgBox::showErrorToUser(getGtkWindow(), error);
    }
}

void Control::releaseRestoredWork() {
    this->restoredWork.reset();
    this->restoredWorkDiscarded = false;
    std::lock_guard lock(this->autosaveFileMutex);
    this->restoredRecordId.clear();
    updateEmergencyRecord();
}

void Control::cancelPrintSession() {
    if (this->printSession) {
        this->printSession->cancel();
        this->printSession.reset();
    }
}

bool Control::hasActivePrintSession() const { return this->printSession && this->printSession->isActive(); }

void Control::setStatusTextEditing(bool editing) {
    xoj::font::setTextEditing(editing);
    if (statusLine) {
        statusLine->setTextEditing(editing);
    }
}

auto Control::autosaveCallback(Control* control) -> bool {
    control->autosaveDue();
    return true;
}

void Control::autosaveDue() { this->postponedAutosave.request(); }

void Control::startAutosave() {
    if (!this->undoRedo->isChangedAutosave()) {
        // do nothing, nothing changed
        return;
    }

    auto* job = new AutosaveJob(this);
    this->scheduler->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
}

void Control::enableAutosave(bool enable) {
    if (this->autosaveTimeout) {
        g_source_remove(this->autosaveTimeout);
        this->autosaveTimeout = 0;
    }
    if (!enable) {
        this->postponedAutosave.cancel();
    }

    if (enable) {
        auto timeout = guint(settings->getAutosaveTimeout()) * 60U;
        this->autosaveTimeout = g_timeout_add_seconds(timeout, xoj::util::wrap_v<autosaveCallback>, this);
    }
}

void Control::updatePageNumbers(size_t page, size_t pdfPage) {
    if (this->win == nullptr) {
        return;
    }

    this->win->updatePageNumbers(page, this->doc->getPageCount(), pdfPage);
    this->sidebar->selectPageNr(page, pdfPage);

    this->metadata->storeMetadata(this->doc->getEvMetadataFilename(), static_cast<int>(page),
                                  getZoomControl()->getZoomReal());
    if (settings->isPageNumberInTitlebarShown()) {
        this->updateWindowTitle();
    }

    updatePageActions();

    if (navHistory) {
        navHistory->prune();
        navHistory->updateActions();
    }
}

NavigationHistory* Control::getNavigationHistory() const { return navHistory.get(); }

bool Control::toggleCompass() {
    return toggleGeometryTool<Compass, xoj::view::CompassView, CompassController, CompassInputHandler,
                              GeometryToolType::COMPASS>();
}
bool Control::toggleSetsquare() {
    return toggleGeometryTool<Setsquare, xoj::view::SetsquareView, SetsquareController, SetsquareInputHandler,
                              GeometryToolType::SETSQUARE>();
}

template <class ToolClass, class ViewClass, class ControllerClass, class InputHandlerClass, GeometryToolType toolType>
bool Control::toggleGeometryTool() {
    bool needsNewGeometryTool = !this->geometryToolController || this->geometryToolController->getType() != toolType;
    this->resetGeometryTool();
    if (!needsNewGeometryTool) {
        return false;
    }
    const auto view = this->win->getXournal()->getViewFor(getCurrentPageNo());
    const auto* xournal = GTK_XOURNAL(this->win->getXournal()->getWidget());
    auto tool = new ToolClass();
    view->addOverlayView(std::make_unique<ViewClass>(tool, view, zoom));
    this->geometryTool = std::unique_ptr<GeometryTool>(tool);
    this->geometryToolController = std::make_unique<ControllerClass>(view, tool);
    auto geometryToolInputHandler =
            std::make_unique<InputHandlerClass>(this->win->getXournal(), geometryToolController.get());
    Range range = view->getVisiblePart();
    if (range.isValid()) {
        double originX = (range.minX + range.maxX) * .5;
        double originY = (range.minY + range.maxY) * .5;
        geometryToolController->translate({originX, originY});
    } else {
        geometryToolController->translate({view->getWidth() * .5, view->getHeight() * .5});
    }
    xournal->input->setGeometryToolInputHandler(std::move(geometryToolInputHandler));
    geometryTool->notify();
    return true;
}

void Control::resetGeometryTool() {
    this->geometryToolController.reset();
    this->geometryTool.reset();
    auto* xournal = GTK_XOURNAL(this->win->getXournal()->getWidget());
    xournal->input->resetGeometryToolInputHandler();
}

void Control::onPageViewRemoved(const XojPageView* view) {
    if (this->geometryToolController && this->geometryToolController->getView() == view) {
        resetGeometryTool();
        this->actionDB->setActionState(Action::SETSQUARE, false);
        this->actionDB->setActionState(Action::COMPASS, false);
    }
}

auto Control::copy() -> bool {
    if (this->win && this->win->getXournal()->copy()) {
        return true;
    }
    return this->clipboardHandler->copy();
}

auto Control::cut() -> bool {
    if (this->win && this->win->getXournal()->cut()) {
        return true;
    }
    return this->clipboardHandler->cut();
}

auto Control::paste() -> bool {
    if (this->win && this->win->getXournal()->paste()) {
        return true;
    }
    return this->clipboardHandler->paste();
}

void Control::selectAlpha(OpacityFeature feature) {
    int alpha = 0;

    switch (feature) {
        case OPACITY_FILL_PEN:
            alpha = this->toolHandler->getPenFill();
            break;
        case OPACITY_FILL_HIGHLIGHTER:
            alpha = this->toolHandler->getHighlighterFill();
            break;
        case OPACITY_SELECT_PDF_TEXT_MARKER:
            alpha = this->toolHandler->getSelectPDFTextMarkerOpacity();
            break;
        case OPACITY_FILL_SHAPE:
            alpha = this->toolHandler->getShapeFillAlpha();
            break;
        default:
            g_warning("Unhandled OpacityFeature for selectAlpha event: %s", opacityFeatureToString(feature).data());
            Stacktrace::printStacktrace();
            break;
    }
    auto dlg = xoj::popup::PopupWindowWrapper<xoj::popup::SelectOpacityDialog>(
            gladeSearchPath, alpha, feature,
            aliveFlag.bind([this, &th = *toolHandler](int alpha, OpacityFeature feature) {
                switch (feature) {
                    case OPACITY_FILL_PEN:
                        th.setPenFill(alpha);
                        break;
                    case OPACITY_FILL_HIGHLIGHTER:
                        th.setHighlighterFill(alpha);
                        break;
                    case OPACITY_SELECT_PDF_TEXT_MARKER:
                        th.setSelectPDFTextMarkerOpacity(alpha);
                        break;
                    case OPACITY_FILL_SHAPE:
                        th.setShapeFillAlpha(alpha);
                        break;
                    default:
                        g_warning("Unhandled OpacityFeature for callback of SelectOpacityDialog: %s",
                                  opacityFeatureToString(feature).data());
                        Stacktrace::printStacktrace();
                        break;
                }
                // The fill opacity changes no tool event
                notifyStyleBars();
            }));
    dlg.show(getGtkWindow());
}

void Control::endGesturesHoldingElements() {
    if (win) {
        win->getXournal()->endGesturesHoldingElements();
    }
}

void Control::clearSelectionEndText(bool keepFocus) {
    // The commands which edit the document call this first
    endGesturesHoldingElements();
    clearSelection(keepFocus);
    if (win) {
        win->getXournal()->endTextAllPages();
    }
}

void Control::settleForOutput() {
    endGesturesHoldingElements();
    if (auto* editor = getTextEditor()) {
        editor->commit();
    } else {
        clearSelection();
    }
}

auto Control::handToOutput() -> OutputSource {
    settleForOutput();
    std::shared_lock lock(*this->doc);
    return OutputSource(this->doc->copyForOutput());
}

void Control::selectAllOnPage() {
    if (auto* editor = getTextEditor()) {
        editor->selectAtCursor(TextEditor::SelectType::ALL);
        return;
    }

    auto pageNr = getCurrentPageNo();
    if (pageNr == npos) {
        return;
    }

    win->getXournal()->clearSelection();

    XojPageView* view = win->getXournal()->getViewFor(pageNr);
    if (view == nullptr) {
        return;
    }

    PageRef page = view->getPage();
    InsertionOrderRef elements;
    {
        std::shared_lock lock(*this->doc);
        Element::Index n = 0;
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            elements.emplace_back(e, n++);
        }
    }
    auto sel = SelectionFactory::createFromElementsOnActiveLayer(this, page, view, std::move(elements));
    win->getXournal()->setSelection(sel.release());
}

void Control::reorderSelection(EditSelection::OrderChange change) {
    EditSelection* sel = win->getXournal()->getSelection();
    if (!sel) {
        return;
    }

    if (auto undoAction = sel->rearrangeInsertionOrder(change)) {
        this->undoRedo->addUndoAction(std::move(undoAction));
    }
}

void Control::editLink() {
    if (!win) {
        return;
    }
    if (const TextEditor* editor = getTextEditor()) {
        editLinkOfWords(*editor);
    } else if (EditSelection* sel = win->getXournal()->getSelection()) {
        win->getXournal()->editLink(*sel->getView(), sel->getRect(),
                                    {.current = sel->getLink(),
                                     .mixedNote = _("The selected objects have different links"),
                                     .apply = [this](LinkTargetPtr target) {
                                         EditSelection* selection = win->getXournal()->getSelection();
                                         if (selection && selection->setLink(target)) {
                                             notifyStyleBars();
                                         }
                                     }});
    }
}

void Control::editLinkOfWords(const TextEditor& editor) {
    const auto words = editor.getWordsToLink();
    if (!words) {
        AdwToast* toast = adw_toast_new(_("Select the words to link first"));
        adw_toast_set_timeout(toast, 3);
        adw_toast_overlay_add_toast(win->getToastOverlay(), toast);
        return;
    }
    this->doc->lock_shared();
    const size_t pageNo = this->doc->indexOf(editor.getPage());
    this->doc->unlock_shared();
    const XojPageView* view = pageNo == npos ? nullptr : win->getXournal()->getViewFor(pageNo);
    if (!view) {
        return;
    }
    const Range area = editor.getBoundsOf(*words);
    win->getXournal()->editLink(*view, {area.minX, area.minY, area.getWidth(), area.getHeight()},
                                {.current = words->current,
                                 .mixedNote = _("The selected words have different links"),
                                 .apply = [this, &editor](LinkTargetPtr target) {
                                     TextEditor* open = getTextEditor();
                                     if (open != &editor) {
                                         return;  // it was closed in the meantime
                                     }
                                     // An input method may have added its text when the popover took the keyboard
                                     if (const auto now = open->getWordsToLink()) {
                                         open->setLink(now->start, now->end, target);
                                     }
                                 }});
}

/**
 * Fire page selected, but first check if the page Number is valid
 *
 * @return the page ID or size_t_npos if the page is not found
 */
auto Control::firePageSelected(const PageRef& page) -> size_t {
    this->doc->lock_shared();
    size_t pageId = this->doc->indexOf(page);
    this->doc->unlock_shared();
    if (pageId == npos) {
        return npos;
    }

    firePageSelected(pageId);
    return pageId;
}

void Control::firePageSelected(size_t page) {
    // After pages were renumbered, the current number can name a page that is not marked as current
    if (page != this->getCurrentPageNo() || (this->win && !this->win->getXournal()->isCurrentPageMarked())) {
        DocumentHandler::firePageSelected(page);
    }
}

void Control::pageScrolledTo(size_t page) {
    if (page != this->getCurrentPageNo()) {
        DocumentHandler::firePageSelected(page);
    }
}

void Control::setToolDrawingType(DrawingType type) {
    if (this->toolHandler->getDrawingType() != type) {
        if (win && win->getXournal()) {
            win->getXournal()->cancelActiveToolInput();
            if (this->toolHandler->getDrawingType() == DRAWING_TYPE_SHAPE_RECOGNIZER) {
                win->getXournal()->resetShapeRecognizers();
            }
        }
        if (this->toolHandler->getDrawingType() == DRAWING_TYPE_SPLINE) {
            // Shape changed from spline to something else: finish ongoing splines
            if (win) {
                win->getXournal()->endSplineAllPages();
            }
        }
        this->toolHandler->setDrawingType(type);
        if (this->actionDB) {
            this->actionDB->setActionState(Action::TOOL_DRAW_COORDINATE_SYSTEM, type == DRAWING_TYPE_COORDINATE_SYSTEM);
            this->actionDB->setActionState(Action::TOOL_DRAW_SPLINE, type == DRAWING_TYPE_SPLINE);
            this->actionDB->setActionState(Action::TOOL_DRAW_SHAPE_RECOGNIZER, type == DRAWING_TYPE_SHAPE_RECOGNIZER);
        }
        if (statusLine) {
            statusLine->updateTool();
        }
        notifyStyleBars();
    }
}

void Control::setFullscreen(bool enabled) {
    win->setFullscreen(enabled);
    actionDB->setActionState(Action::FULLSCREEN, enabled);
}

void Control::setShowSidebar(bool enabled) {
    win->setSidebarVisible(enabled);
    actionDB->setActionState(Action::SHOW_SIDEBAR, enabled);

    if (settings->isSidebarVisible() != enabled &&
        settings->getActiveViewMode() == PresetViewModeIds::VIEW_MODE_DEFAULT) {
        settings->setSidebarVisible(enabled);
        ViewMode viewMode = settings->getViewModes()[PresetViewModeIds::VIEW_MODE_DEFAULT];
        viewMode.showSidebar = enabled;
        settings->setViewMode(PresetViewModeIds::VIEW_MODE_DEFAULT, viewMode);
    }
}

void Control::setShowToolbar(bool enabled) {
    win->setToolbarVisible(enabled);
    actionDB->setActionState(Action::SHOW_TOOLBAR, enabled);

    if (settings->isToolbarVisible() != enabled &&
        settings->getActiveViewMode() == PresetViewModeIds::VIEW_MODE_DEFAULT) {
        settings->setToolbarVisible(enabled);
        ViewMode viewMode = settings->getViewModes()[PresetViewModeIds::VIEW_MODE_DEFAULT];
        viewMode.showToolbar = enabled;
        settings->setViewMode(PresetViewModeIds::VIEW_MODE_DEFAULT, viewMode);
    }
}

void Control::disableSidebarTmp(bool disabled) { this->sidebar->setTmpDisabled(disabled); }

void Control::addDefaultPage(const std::optional<PageTemplateSettings>& pageTemplate, Document* doc) {
    const auto& model = pageTemplate.value_or(this->settings->getPageTemplateSettings());

    auto page = std::make_shared<XojPage>(model.getPageWidth(), model.getPageHeight());
    page->setBackgroundColor(model.getBackgroundColor());
    page->setBackgroundType(model.getBackgroundType());

    if (doc == nullptr || doc == this->doc) {
        // Apply to the curent document
        this->doc->lock();
        this->doc->addPage(std::move(page));
        this->doc->unlock();
    } else {
        doc->addPage(std::move(page));
    }
}

std::vector<size_t> Control::getSelectedPageIndices() const {
    std::vector<size_t> selected;
    if (this->sidebar) {
        selected = this->sidebar->getSelectedPages();
    }
    const size_t pageCount = this->doc ? this->doc->getPageCount() : 0;
    selected.erase(std::remove_if(selected.begin(), selected.end(),
                                  [pageCount](size_t idx) { return idx == npos || idx >= pageCount; }),
                   selected.end());
    std::sort(selected.begin(), selected.end());
    selected.erase(std::unique(selected.begin(), selected.end()), selected.end());
    if (selected.empty()) {
        const size_t cur = getCurrentPageNo();
        if (cur != npos && cur < pageCount) {
            selected.push_back(cur);
        }
    }
    return selected;
}

void Control::updatePageActions() {
    if (!this->actionDB) {
        return;  // Without a window, there are no actions
    }
    auto currentPage = getCurrentPageNo();
    auto pageCount = this->doc->getPageCount();
    auto selected = getSelectedPageIndices();
    this->actionDB->enableAction(Action::DELETE_PAGE, pageCount > 1 && selected.size() < pageCount);
    this->actionDB->enableAction(Action::MOVE_PAGE_TOWARDS_BEGINNING, !selected.empty() && selected.front() > 0);
    this->actionDB->enableAction(Action::MOVE_PAGE_TOWARDS_END, !selected.empty() && selected.back() + 1 < pageCount);

    this->actionDB->enableAction(Action::GOTO_FIRST, currentPage != 0);
    this->actionDB->enableAction(Action::GOTO_PREVIOUS, currentPage != 0);
    this->actionDB->enableAction(Action::GOTO_PREVIOUS_ANNOTATED_PAGE, currentPage != 0);
    this->actionDB->enableAction(Action::GOTO_PAGE, pageCount > 1);
    this->actionDB->enableAction(Action::GOTO_NEXT, currentPage < pageCount - 1);
    this->actionDB->enableAction(Action::GOTO_LAST, currentPage < pageCount - 1);
    this->actionDB->enableAction(Action::GOTO_NEXT_ANNOTATED_PAGE, currentPage < pageCount - 1);
}

void Control::deletePage() {
    clearSelectionEndText();

    const size_t totalPages = this->doc->getPageCount();
    // don't allow delete pages if we have less than 2 pages,
    // so we can be (more or less) sure there is at least one page.
    if (totalPages < 2) {
        return;
    }

    auto selected = getSelectedPageIndices();
    if (selected.empty() || selected.size() >= totalPages) {
        return;
    }

    removePages(selected);
    showPageAfterDelete(selected.front());
}

bool Control::deletePages(std::vector<size_t> pages) {
    std::sort(pages.begin(), pages.end());
    pages.erase(std::unique(pages.begin(), pages.end()), pages.end());
    if (pages.empty()) {
        return true;
    }
    const size_t totalPages = this->doc->getPageCount();
    if (pages.back() >= totalPages || pages.size() >= totalPages) {
        return false;
    }

    clearSelectionEndText();
    const PageRef current = getCurrentPage();
    removePages(pages);

    this->doc->lock_shared();
    const size_t kept = this->doc->indexOf(current);
    this->doc->unlock_shared();
    showPageAfterDelete(kept != npos ? kept : pages.front());
    return true;
}

void Control::removePages(const std::vector<size_t>& pages) {
    std::unique_ptr<GroupUndoAction> group = pages.size() > 1 ? std::make_unique<GroupUndoAction>() : nullptr;

    // Delete from highest to lowest index so earlier indices stay valid and undo restores lowest-to-highest.
    for (auto it = pages.rbegin(); it != pages.rend(); ++it) {
        const size_t pNr = *it;
        this->doc->lock_shared();
        PageRef page = doc->getPage(pNr);
        this->doc->unlock_shared();
        if (!page) {
            continue;
        }

        // first send event, then delete page...
        firePageDeleted(pNr);

        this->doc->lock();
        doc->deletePage(pNr);
        this->doc->unlock();

        auto undo = std::make_unique<InsertDeletePageUndoAction>(page, pNr, false);
        if (group) {
            group->addAction(std::move(undo));
        } else {
            this->undoRedo->addUndoAction(std::move(undo));
        }
    }

    if (group) {
        this->undoRedo->addUndoAction(std::move(group));
    }
}

void Control::showPageAfterDelete(size_t page) {
    page = std::min(page, this->doc->getPageCount() - 1);

    scrollHandler->scrollToPage(page);
    firePageSelected(std::min(getCurrentPageNo(), this->doc->getPageCount() - 1));
    if (this->win) {
        this->win->getXournal()->forceUpdatePagenumbers();
    }
    updatePageActions();
}

void Control::duplicatePage() {
    // What is selected or being typed belongs to the page: back onto it before it is copied
    clearSelectionEndText();

    auto selected = getSelectedPageIndices();
    if (selected.empty()) {
        return;
    }
    if (selected.size() == 1) {
        auto page = this->doc->getPage(selected.front());
        if (!page) {
            return;
        }
        auto pageCopy = std::make_shared<XojPage>(*page);
        for (Layer* l: pageCopy->getLayers()) {
            xoj::shape::remapIds(l->getElements());
        }
        insertPage(pageCopy, selected.front() + 1);
        return;
    }

    const size_t insertPos = selected.back() + 1;
    auto group = std::make_unique<GroupUndoAction>();
    std::vector<PageRef> copies;
    copies.reserve(selected.size());
    this->doc->lock_shared();
    for (size_t idx: selected) {
        if (auto page = this->doc->getPage(idx)) {
            auto pageCopy = std::make_shared<XojPage>(*page);
            for (Layer* l: pageCopy->getLayers()) {
                xoj::shape::remapIds(l->getElements());
            }
            copies.push_back(std::move(pageCopy));
        }
    }
    this->doc->unlock_shared();

    if (copies.empty()) {
        return;
    }

    this->doc->lock();
    for (size_t i = 0; i < copies.size(); ++i) {
        this->doc->insertPage(copies[i], insertPos + i);
        group->addAction(std::make_unique<InsertDeletePageUndoAction>(copies[i], insertPos + i, true));
    }
    this->doc->unlock();

    this->undoRedo->addUndoAction(std::move(group));
    for (size_t i = 0; i < copies.size(); ++i) {
        firePageInserted(insertPos + i);
    }
    getCursor()->updateCursor();
    scrollHandler->scrollToPage(insertPos);
    firePageSelected(insertPos);
    updatePageActions();
}

void Control::movePages(std::vector<size_t> sortedOldIndices, size_t insertBeforeIndex) {
    const size_t totalPages = this->doc->getPageCount();
    sortedOldIndices.erase(std::remove_if(sortedOldIndices.begin(), sortedOldIndices.end(),
                                          [totalPages](size_t idx) { return idx >= totalPages; }),
                           sortedOldIndices.end());
    std::sort(sortedOldIndices.begin(), sortedOldIndices.end());
    sortedOldIndices.erase(std::unique(sortedOldIndices.begin(), sortedOldIndices.end()), sortedOldIndices.end());

    auto moves = MovePagesUndoAction::computeMoves(sortedOldIndices, insertBeforeIndex, totalPages);
    if (moves.empty()) {
        return;
    }

    clearSelectionEndText();
    const PageRef activePage = getCurrentPage();

    {
        auto lock = std::unique_lock(*this->doc);
        for (const auto& [from, to]: moves) {
            this->doc->movePage(from, to);
        }
    }

    for (const auto& [from, to]: moves) {
        this->firePageMoved(from, to);
    }

    this->undoRedo->addUndoAction(std::make_unique<MovePagesUndoAction>(std::move(moves), sortedOldIndices.size()));

    if (activePage) {
        const size_t newActiveIdx = this->doc->indexOf(activePage);
        if (newActiveIdx != npos) {
            this->firePageSelected(newActiveIdx);
            this->getScrollHandler()->scrollToPage(newActiveIdx);
        }
    }
    updatePageActions();
}

void Control::movePageTowardsBeginning() {
    auto selected = getSelectedPageIndices();
    if (selected.empty() || selected.front() == 0) {
        return;
    }
    movePages(selected, selected.front() - 1);
}

void Control::movePageTowardsEnd() {
    auto selected = getSelectedPageIndices();
    const size_t pageCount = this->doc->getPageCount();
    if (selected.empty() || selected.back() + 1 >= pageCount) {
        return;
    }
    movePages(selected, selected.back() + 2);
}

void Control::rotatePages(const std::vector<size_t>& pageNumbers, int degreesCW) {
    xoj::PageChange change;
    change.degreesCW = degreesCW;
    transformPages(pageNumbers, change);
}

void Control::transformPages(const std::vector<size_t>& pageNumbers, const xoj::PageChange& change) {
    std::vector<PageRef> pages;
    {
        auto lock = std::unique_lock(*this->doc);
        this->doc->ensurePdfBytesLoaded();
        for (size_t nr: pageNumbers) {
            if (auto page = this->doc->getPage(nr)) {
                pages.push_back(std::move(page));
            }
        }
    }

    auto action = std::make_unique<TransformPagesUndoAction>(pages, change);
    if (action->empty()) {
        return;
    }
    if (!action->redo(this)) {
        XojMsgBox::showErrorToUser(this->getGtkWindow(), action->getErrorMessage());
        return;
    }
    this->undoRedo->addUndoAction(std::move(action));
}

void Control::insertPdfPages() {
    clearSelectionEndText();

    xoj::OpenDlg::showImportPdfDialog(getGtkWindow(), this->settings, aliveFlag.bind([this](fs::path file) {
        auto popup = xoj::popup::PopupWindowWrapper<xoj::popup::ImportPdfPagesDialog>(
                this->getGladeSearchPath(), std::move(file),
                aliveFlag.bind([this](const xoj::popup::ImportPdfPagesSelection& selection) {
                    using Position = xoj::popup::PdfInsertPosition;
                    const size_t current = this->getCurrentPageNo();
                    size_t position = this->doc->getPageCount();
                    if (current != npos && selection.position != Position::AT_END) {
                        position = selection.position == Position::BEFORE_CURRENT ? current : current + 1;
                    }
                    if (const auto error = this->insertPdfPages(selection.pdfPath, selection.pages, position);
                        !error.empty()) {
                        XojMsgBox::showErrorToUser(this->getGtkWindow(), error);
                    }
                }));
        popup.show(getGtkWindow());
    }));
}

auto Control::insertPdfPages(const fs::path& file, const std::vector<size_t>& pdfPages, size_t position)
        -> std::string {
    auto group = std::make_unique<GroupUndoAction>();
    {
        auto lock = std::unique_lock(*this->doc);
        const bool hasPdf = this->doc->ensurePdfBytesLoaded();
        if (!hasPdf) {
            // Pages that wait for a missing PDF would show the inserted one instead
            for (size_t i = 0; i < this->doc->getPageCount(); ++i) {
                if (this->doc->getPage(i)->getBackgroundType().isPdfPage()) {
                    return _("The background PDF of this document is missing. Locate it before inserting other PDF "
                             "pages.");
                }
            }
        }

        const auto edited = xoj::pdf::PdfDocumentEditor::appendPagesFromFile(this->doc->getPdfBytes(), file, pdfPages,
                                                                             this->doc->getPassword());
        if (!edited) {
            return edited.errorMessage;
        }
        std::string error;
        auto record = PdfEditRecord::perform(*this->doc, edited.bytes, error);
        if (!record) {
            return error;
        }
        group->addAction(std::make_unique<PdfEditUndoAction>(std::move(*record), _("Page inserted")));

        position = std::min(position, this->doc->getPageCount());
        for (size_t i = 0; i < edited.pages.size(); ++i) {
            const auto pdfPage = this->doc->getPdfPage(edited.pages[i]);
            auto page = std::make_shared<XojPage>(pdfPage->getWidth(), pdfPage->getHeight());
            page->setBackgroundPdfPageNr(edited.pages[i]);
            this->doc->insertPage(page, position + i);
            group->addAction(std::make_unique<InsertDeletePageUndoAction>(page, position + i, true));
        }
    }

    this->undoRedo->addUndoAction(std::move(group));
    // The caches need the new PDF before the new pages come up
    fireDocumentChanged(DOCUMENT_CHANGE_PDF_UPDATED);
    for (size_t i = 0; i < pdfPages.size(); ++i) {
        firePageInserted(position + i);
    }
    getCursor()->updateCursor();
    getScrollHandler()->scrollToPage(position);
    firePageSelected(position);
    updatePageActions();
    return {};
}

/// Remove mnemonic indicators in menu labels
static std::string removeMnemonics(std::string orig) {
    std::regex reg("_(.)");
    return std::regex_replace(orig, reg, "$1");
}

void Control::askInsertPdfPage(size_t pdfPage) {
    using Responses = enum { CANCEL = 1, AFTER = 2, END = 3 };
    std::vector<XojMsgBox::Button> buttons = {{_("Cancel"), Responses::CANCEL},
                                              {_("Insert after current page"), Responses::AFTER},
                                              {_("Insert at end"), Responses::END}};

    // Must match the labels in main.glade and PageTypeHandler.cpp
    std::string pathToMenuEntry = removeMnemonics(_("_Journal") + std::string(" → ") + _("Paper B_ackground") +
                                                  std::string(" → ") + _("With PDF background"));

    XojMsgBox::askQuestion(this->getGtkWindow(),
                           FS(_F("Your current document does not contain PDF Page no {1}\n"
                                 "Would you like to insert this page?\n\n"
                                 "Tip: You can select {2} to insert a PDF page.") %
                              static_cast<int64_t>(pdfPage + 1) % pathToMenuEntry),
                           "", buttons, aliveFlag.bind([ctrl = this, pdfPage](int response) {
                               if (response == Responses::AFTER || response == Responses::END) {
                                   Document* doc = ctrl->getDocument();

                                   doc->lock_shared();
                                   size_t position = response == Responses::AFTER ? ctrl->getCurrentPageNo() + 1 :
                                                                                    doc->getPageCount();
                                   XojPdfPageSPtr pdf = doc->getPdfPage(pdfPage);
                                   doc->unlock_shared();

                                   if (pdf) {
                                       auto page = std::make_shared<XojPage>(pdf->getWidth(), pdf->getHeight());
                                       page->setBackgroundPdfPageNr(pdfPage);
                                       ctrl->insertPage(page, position);
                                   }
                               }
                           }));
}

void Control::insertNewPage(size_t position, bool automatedInsertion) {
    pageBackgroundChangeController->insertNewPage(position, automatedInsertion);
}

void Control::appendNewPdfPages() {
    size_t pageCount = 0;
    std::vector<std::pair<size_t, XojPdfPageSPtr>> newPdfPages;
    {
        auto lock = std::shared_lock(*this->doc);
        pageCount = this->doc->getPageCount();
        const size_t pdfPageCount = this->doc->getPdfPageCount();

        // Pages may have been moved or inserted in any order: the new ones come after the highest one shown anywhere
        size_t next = 0;
        for (size_t i = 0; i < pageCount; ++i) {
            const auto page = this->doc->getPage(i);
            if (page->getBackgroundType().isPdfPage() && page->getPdfPageNr() < pdfPageCount) {
                next = std::max(next, page->getPdfPageNr() + 1);
            }
        }
        for (; next < pdfPageCount; ++next) {
            newPdfPages.emplace_back(next, this->doc->getPdfPage(next));
        }
    }

    if (newPdfPages.empty()) {
        string msg = FS(_F("No pdf pages available to append. You may need to reopen the document first."));
        XojMsgBox::showErrorToUser(getGtkWindow(), msg);
        return;
    }
    for (const auto& [pdfPageNr, pdf]: newPdfPages) {
        if (pdf) {
            auto newPage = std::make_shared<XojPage>(pdf->getWidth(), pdf->getHeight());
            newPage->setBackgroundPdfPageNr(pdfPageNr);
            insertPage(newPage, pageCount++);
        } else {
            string msg = FS(_F("Unable to retrieve pdf page."));  // should not happen
            XojMsgBox::showErrorToUser(getGtkWindow(), msg);
        }
    }
}

void Control::insertPage(const PageRef& page, size_t position, bool shouldScrollToPage) {
    this->doc->lock();
    this->doc->insertPage(page, position);  // insert the new page to the document and update page numbers
    this->doc->unlock();
    undoRedo->addUndoAction(std::make_unique<InsertDeletePageUndoAction>(page, position, true));

    // notify document listeners about the inserted page; this creates the new XojViewPage, recalculates the layout
    // and creates a preview page in the sidebar
    firePageInserted(position);

    getCursor()->updateCursor();

    // make the inserted page fully visible (or at least as much from the top which fits on the screen),
    // and make the page appear selected
    if (shouldScrollToPage) {
        scrollHandler->scrollToPage(position);
        firePageSelected(position);
    }

    updatePageActions();
}

void Control::gotoPage() {
    auto popup = xoj::popup::PopupWindowWrapper<xoj::popup::GotoDialog>(
            this->gladeSearchPath, this->getCurrentPageNo(), this->doc->getPageCount(),
            this->aliveFlag.bind([scroll = this->scrollHandler](size_t pageNumber) {
                xoj_assert(pageNumber != 0);
                scroll->jumpToPage(pageNumber - 1);
            }));
    popup.show(GTK_WINDOW(this->win->getWindow()));
}

void Control::updateBackgroundSizeButton() {
    if (this->win == nullptr) {
        return;
    }

    // Update paper color button
    auto const& p = getCurrentPage();
    if (!p || this->win == nullptr) {
        return;
    }

    PageType bg = p->getBackgroundType();
    this->actionDB->enableAction(Action::PAPER_BACKGROUND_COLOR, !bg.isSpecial());
}

void Control::paperTemplate() {
    auto popup = xoj::popup::PopupWindowWrapper<xoj::popup::PageTemplateDialog>(this->gladeSearchPath, settings,
                                                                                win->getToolMenuHandler(), pageTypes);
    popup.show(GTK_WINDOW(this->win->getWindow()));
}

void Control::paperFormat() {
    const size_t current = getCurrentPageNo();
    if (current == npos || current >= this->doc->getPageCount()) {
        return;
    }
    clearSelectionEndText();

    auto popup = xoj::popup::PopupWindowWrapper<xoj::popup::PageTransformDialog>(
            this->gladeSearchPath, this->settings, this->doc, current, getSelectedPageIndices(),
            aliveFlag.bind([this](const std::vector<size_t>& pages, const xoj::PageChange& change) {
                transformPages(pages, change);
            }));
    popup.show(GTK_WINDOW(this->win->getWindow()));
}

void Control::changePageBackgroundColor() {
    auto pNr = getCurrentPageNo();
    this->doc->lock_shared();
    auto const& p = this->doc->getPage(pNr);
    this->doc->unlock_shared();

    if (!p) {
        return;
    }

    clearSelectionEndText();

    PageType bg = p->getBackgroundType();
    if (bg.isSpecial()) {
        return;
    }

    xoj::popup::PopupWindowWrapper<SelectBackgroundColorDialog> dlg(this, aliveFlag.bind([p, ctrl = this](Color color) {
        const Color before = p->getBackgroundColor();
        // The page may have moved, or be gone, since the dialog was opened
        if (color != before && PageBackgroundColorUndoAction::apply(ctrl, p, color)) {
            ctrl->undoRedo->addUndoAction(std::make_unique<PageBackgroundColorUndoAction>(p, before, color));
        }
    }));
    dlg.show(GTK_WINDOW(this->win->getWindow()));
}

void Control::setViewPairedPages(bool enabled) {
    settings->setShowPairedPages(enabled);
    win->getXournal()->layoutPages();
    scrollHandler->scrollToPage(getCurrentPageNo());
}

void Control::setViewFullscreenMode(bool enabled) {
    if (enabled) {
        this->loadViewMode(VIEW_MODE_FULLSCREEN);
    } else {
        this->loadViewMode(VIEW_MODE_DEFAULT);
    }
}

void Control::setViewPresentationMode(bool enabled) {
    const size_t preservedPage = win->getXournal() ? win->getXournal()->getCurrentPage() : npos;
    {
        std::optional<Layout::DelayUpdateGuard> guard;
        if (auto* xournal = win->getXournal()) {
            guard.emplace(*xournal->getLayout(), /*fullRepaint=*/true);
        }

        if (enabled) {
            this->loadViewMode(VIEW_MODE_PRESENTATION);

            bool success = zoom->updateZoomPresentationValue();
            if (!success) {
                g_warning("Error calculating zoom value");
                return;
            }
        } else {
            this->loadViewMode(VIEW_MODE_DEFAULT);

            if (settings->isViewFixedRows()) {
                setViewRows(settings->getViewRows());
            } else {
                setViewColumns(settings->getViewColumns());
            }

            setViewLayoutVert(settings->getViewLayoutVert());
            setViewLayoutR2L(settings->getViewLayoutR2L());
            setViewLayoutB2T(settings->getViewLayoutB2T());
        }
        zoom->setZoomPresentationMode(enabled);
        settings->setPresentationMode(enabled);

        // The layout's mapper and padding depend on the mode: recompute and keep the current page visible/centered
        if (auto* xournal = win->getXournal()) {
            xournal->layoutPages();
            if (preservedPage != npos) {
                xournal->scrollTo(preservedPage);
            }
        }
    }

    // Presentation shows nothing but the page: no header bar, palette, sidebar or status line
    if (GtkWidget* status = win->get("statusLine")) {
        gtk_widget_set_visible(status, !enabled);
    }

    // Disable Zoom
    this->actionDB->enableAction(Action::ZOOM_IN, !enabled);
    this->actionDB->enableAction(Action::ZOOM_OUT, !enabled);
    this->actionDB->enableAction(Action::ZOOM_FIT, !enabled);
    this->actionDB->enableAction(Action::ZOOM_100, !enabled);
    this->actionDB->enableAction(Action::ZOOM, !enabled);

    // TODO Figure out how to replace this
    // fireEnableAction(ACTION_FOOTER_ZOOM_SLIDER, !enabled);

    this->actionDB->enableAction(Action::SET_LAYOUT_BOTTOM_TO_TOP, !enabled);
    this->actionDB->enableAction(Action::SET_LAYOUT_RIGHT_TO_LEFT, !enabled);
    this->actionDB->enableAction(Action::SET_LAYOUT_VERTICAL, !enabled);
    this->actionDB->enableAction(Action::SET_COLUMNS_OR_ROWS, !enabled);

    // disable selection of scroll hand tool
    // TODO Figure out how to replace this
    // fireEnableAction(ACTION_TOOL_HAND, !enabled);

    win->getXournal()->layoutPages();
    scrollHandler->scrollToPage(getCurrentPageNo());
}

void Control::setPairsOffset(int numOffset) {
    settings->setPairsOffset(numOffset);
    settings->deliverChanges();  // The pages are laid out anew
}

void Control::setViewColumns(int numColumns) {
    settings->setViewColumns(numColumns);
    settings->setViewFixedRows(false);
    win->getXournal()->layoutPages();
    scrollHandler->scrollToPage(getCurrentPageNo());
}

void Control::setViewRows(int numRows) {
    settings->setViewRows(numRows);
    settings->setViewFixedRows(true);
    win->getXournal()->layoutPages();
    scrollHandler->scrollToPage(getCurrentPageNo());
}

void Control::setViewLayoutVert(bool vert) {
    settings->setViewLayoutVert(vert);
    win->getXournal()->layoutPages();
    scrollHandler->scrollToPage(getCurrentPageNo());
}

void Control::setViewLayoutR2L(bool r2l) {
    settings->setViewLayoutR2L(r2l);
    win->getXournal()->layoutPages();
    scrollHandler->scrollToPage(getCurrentPageNo());
}

void Control::setViewLayoutB2T(bool b2t) {
    settings->setViewLayoutB2T(b2t);
    win->getXournal()->layoutPages();
    scrollHandler->scrollToPage(getCurrentPageNo());
}

auto Control::getCurrentPageNo() const -> size_t {
    if (this->win) {
        return this->win->getXournal()->getCurrentPage();
    }
    return 0;
}

auto Control::searchTextOnPage(const std::string& text, size_t pageNumber, size_t index, size_t* occurrences,
                               XojPdfRectangle* matchRect) -> bool {
    return getWindow()->getXournal()->searchTextOnPage(text, pageNumber, index, occurrences, matchRect);
}

auto Control::getCurrentPage() -> PageRef {
    this->doc->lock_shared();
    PageRef p = this->doc->getPage(getCurrentPageNo());
    this->doc->unlock_shared();

    return p;
}

void Control::undoRedoChanged() {
    if (this->actionDB) {
        this->actionDB->enableAction(Action::UNDO, undoRedo->canUndo());
        this->actionDB->enableAction(Action::REDO, undoRedo->canRedo());
    }

    if (this->win) {
        this->win->setUndoDescription(undoRedo->undoDescription());
        this->win->setRedoDescription(undoRedo->redoDescription());
        updateWindowTitle();
    }
    notifyStyleBars();
}

void Control::undoRedoPageChanged(PageRef page) {
    if (std::find(begin(this->changedPages), end(this->changedPages), page) == end(this->changedPages)) {
        this->changedPages.emplace_back(std::move(page));
    }
}

void Control::selectTool(ToolType type) {
    prepareToolChange(isSelectToolType(type));
    toolHandler->selectTool(type);
    toolHandler->fireToolChanged();
}

bool Control::selectTool(std::string_view id) {
    const auto* tool = toolHandler->getToolRegistry().find(id);
    if (!tool) {
        return false;
    }
    if (const ToolType type = tool->spec().type; type != TOOL_NONE) {
        selectTool(type);
        return true;
    }
    if (tool->spec().requiresClearedSelection) {
        clearSelection();
    }
    prepareToolChange(tool->spec().isSelect);
    toolHandler->selectTool(id);
    toolHandler->fireToolChanged();
    return true;
}

void Control::prepareToolChange(bool toSelectTool) {
    // Picking any tool commits an open shape label: the label editor belongs to the select tool that opened it, and
    // its text element is a copy that dies with the editor (it is never a text box of the layer)
    if (win) {
        if (auto* editor = this->win->getXournal()->getTextEditor(); editor && editor->getLabelShape()) {
            this->win->getXournal()->endTextAllPages();
        }
    }

    // keep text-selection when switching from text to seletion tool
    auto oldTool = getToolHandler()->getActiveTool();
    if (oldTool && win && toSelectTool && oldTool->getToolType() == ToolType::TOOL_TEXT &&
        this->win->getXournal()->getTextEditor() &&
        this->win->getXournal()->getTextEditor()->getLabelShape() == nullptr) {
        auto xournal = this->win->getXournal();
        auto* editor = xournal->getTextEditor();
        editor->commitImContext();
        if (!editor->bufferEmpty()) {
            Text* textobj = editor->getElementAfterClosing();
            PageRef editorPage = editor->getPage();
            Layer* editorLayer = editor->getLayer();
            clearSelectionEndText();

            if (editorPage) {
                bool layerValid = false;
                for (const auto* l: editorPage->getLayers()) {
                    if (l == editorLayer) {
                        layerValid = true;
                        break;
                    }
                }
                if (!layerValid) {
                    editorLayer = editorPage->getSelectedLayer();
                }

                XojPageView* view = xournal->getViewFor(editorPage);
                if (view != nullptr && editorLayer != nullptr) {
                    auto sel = SelectionFactory::createFromElementOnLayer(this, editorPage, editorLayer, view, textobj);
                    xournal->setSelection(sel.release());
                }
            }
        }
    }

    if (win && win->getXournal()) {
        win->getXournal()->cancelActiveToolInput();
    }
}

void Control::selectShapeTool(ShapeToolKind kind) {
    if (requiresClearedSelection(TOOL_SHAPE)) {
        clearSelection();
    }
    selectTool(TOOL_SHAPE);  // the active tool is now the toolbar's Shape tool
    if (toolHandler->getShapeKind() != kind) {
        toolHandler->setShapeKind(kind);
        updateShapeKindActions();
        if (statusLine) {
            statusLine->updateTool();
        }
    }
}

void Control::updateShapeKindActions() {
    const bool shapeActive = toolHandler->getToolType() == TOOL_SHAPE;
    const ShapeToolKind current = toolHandler->getShapeKind();
    for (size_t i = 0; i < SHAPE_TOOL_KIND_COUNT; ++i) {
        const auto& spec = getShapeToolKindSpec(static_cast<ShapeToolKind>(i));
        this->actionDB->enableAction(spec.action, true);
        this->actionDB->setActionState(spec.action, shapeActive && spec.kind == current);
    }
}

void Control::selectDefaultTool() {
    ButtonConfig* cfg = settings->getButtonConfig(Button::BUTTON_DEFAULT);
    cfg->applyConfigToToolbarTool(toolHandler);

    if (toolHandler->getToolType() != TOOL_NONE) {
        selectTool(toolHandler->getToolType());
    }
}

void Control::toolChanged() {
    this->events->note(xoj::events::Event::TOOL);
    ToolType type = toolHandler->getToolType();

    this->actionDB->setActionState(Action::SELECT_TOOL, type);

    // The pen/highlighter drawing modes
    this->actionDB->enableAction(Action::TOOL_DRAW_COORDINATE_SYSTEM,
                                 toolHandler->hasCapability(TOOL_CAP_COORDINATE_SYSTEM));
    this->actionDB->enableAction(Action::TOOL_DRAW_SPLINE, toolHandler->hasCapability(TOOL_CAP_SPLINE));
    this->actionDB->enableAction(Action::TOOL_DRAW_SHAPE_RECOGNIZER, toolHandler->hasCapability(TOOL_CAP_RECOGNIZER));

    DrawingType dt = toolHandler->getDrawingType();
    this->actionDB->setActionState(Action::TOOL_DRAW_COORDINATE_SYSTEM, dt == DRAWING_TYPE_COORDINATE_SYSTEM);
    this->actionDB->setActionState(Action::TOOL_DRAW_SPLINE, dt == DRAWING_TYPE_SPLINE);
    this->actionDB->setActionState(Action::TOOL_DRAW_SHAPE_RECOGNIZER, dt == DRAWING_TYPE_SHAPE_RECOGNIZER);

    // The shape kinds select the Shape tool: always enabled, checked for the kind of an active Shape tool
    updateShapeKindActions();

    bool enableSize = toolHandler->hasCapability(TOOL_CAP_SIZE);
    this->actionDB->enableAction(Action::TOOL_SIZE, enableSize);
    if (enableSize) {
        toolSizeChanged();
    }

    // Set or reset the lineStyle
    toolLineStyleChanged();

    bool enableFill = toolHandler->hasCapability(TOOL_CAP_FILL);
    this->actionDB->enableAction(Action::TOOL_FILL, enableFill);
    this->actionDB->enableAction(Action::TOOL_FILL_OPACITY, toolHandler->getFillOpacityFeature() != OPACITY_NONE);
    if (enableFill) {
        toolFillChanged();
    }

    bool enableColor = toolHandler->hasCapability(TOOL_CAP_COLOR);
    this->actionDB->enableAction(Action::TOOL_COLOR, enableColor);
    this->actionDB->enableAction(Action::SELECT_COLOR, enableColor);
    if (enableColor) {
        toolColorChanged();
    }

    bool enableTextAlign = toolHandler->hasCapability(TOOL_CAP_ALIGN);
    this->actionDB->enableAction(Action::TEXT_ALIGNMENT, enableTextAlign);
    if (enableTextAlign) {
        this->actionDB->setActionState(Action::TEXT_ALIGNMENT, toolHandler->getActiveTool()->getTextAlignment());
    }
    bool enableTextJustify = toolHandler->hasCapability(TOOL_CAP_JUSTIFY);
    this->actionDB->enableAction(Action::TEXT_JUSTIFY, enableTextJustify);
    if (enableTextJustify) {
        this->actionDB->setActionState(Action::TEXT_JUSTIFY, toolHandler->getActiveTool()->getTextJustify());
    }

    const bool enableTextFormatting = type == TOOL_TEXT;
    for (auto action: {Action::TEXT_BOLD, Action::TEXT_ITALIC, Action::TEXT_UNDERLINE, Action::TEXT_STRIKETHROUGH,
                       Action::TEXT_SUPERSCRIPT, Action::TEXT_SUBSCRIPT}) {
        this->actionDB->enableAction(action, enableTextFormatting);
        if (!enableTextFormatting) {
            this->actionDB->setActionState(action, false);
        }
    }
    if (!this->getTextEditor()) {
        this->actionDB->enableAction(Action::TEXT_HIGHLIGHT, false);
    }
    if (enableTextFormatting) {
        if (auto* editor = this->getTextEditor(); editor) {
            editor->updateFormattingActions();
        } else {
            // Idle Text tool: the toggles are the formatting of the next new text box
            syncTextDefaultActions();
        }
    }

    getCursor()->updateCursor();

    if (win) {
        // A shape label editor ends with any tool change, even to the Text tool (see selectTool)
        auto* editor = win->getXournal()->getTextEditor();
        if (type != TOOL_TEXT || (editor && editor->getLabelShape())) {
            win->getXournal()->endTextAllPages();
        }
    }
    if (type != TOOL_LINK) {
        if (win) {
            win->getXournal()->endLinkAllPages();
        }
    }
    if (toolHandler->getDrawingType() != DRAWING_TYPE_SPLINE) {
        if (win) {
            win->getXournal()->endSplineAllPages();
        }
    }
    if (toolHandler->getDrawingType() != DRAWING_TYPE_SHAPE_RECOGNIZER) {
        if (win) {
            win->getXournal()->resetShapeRecognizers();
        }
    }
    if (statusLine) {
        statusLine->updateTool();
    }
    notifyStyleBars();
}

void Control::eraserSizeChanged() {
    this->actionDB->setActionState(Action::TOOL_ERASER_SIZE, toolHandler->getEraserSize());
}

void Control::penSizeChanged() { this->actionDB->setActionState(Action::TOOL_PEN_SIZE, toolHandler->getPenSize()); }

void Control::highlighterSizeChanged() {
    this->actionDB->setActionState(Action::TOOL_HIGHLIGHTER_SIZE, toolHandler->getHighlighterSize());
}

void Control::toolSizeChanged() {
    if (this->actionDB) {
        if (toolHandler->getToolType() == TOOL_PEN) {
            penSizeChanged();
        } else if (toolHandler->getToolType() == TOOL_ERASER) {
            eraserSizeChanged();
        } else if (toolHandler->getToolType() == TOOL_HIGHLIGHTER) {
            highlighterSizeChanged();
        }

        this->actionDB->setActionState(Action::TOOL_SIZE, toolHandler->getSize());
    }

    if (auto* c = getCursor()) {
        c->updateCursor();
    }
    if (statusLine) {
        statusLine->updateTool();
    }
    notifyStyleBars();
}

void Control::toolFillChanged() {
    if (this->actionDB) {
        this->actionDB->setActionState(Action::TOOL_FILL, toolHandler->getFill() != -1);
        this->actionDB->setActionState(Action::TOOL_PEN_FILL, toolHandler->getPenFillEnabled());
        this->actionDB->setActionState(Action::TOOL_HIGHLIGHTER_FILL, toolHandler->getHighlighterFillEnabled());
    }
    notifyStyleBars();
}

void Control::toolLineStyleChanged() {
    if (this->actionDB) {
        std::optional<string> style = getLineStyleToSelect();
        this->actionDB->setActionState(Action::TOOL_PEN_LINE_STYLE, style ? style->c_str() : "none");
    }
    notifyStyleBars();
}

void Control::toolShapeSettingsChanged() {
    // May fire at startup, before the window and its style row exist
    notifyStyleBars();
}

void Control::eraserTypeChanged() {
    if (this->actionDB) {
        this->actionDB->setActionState(Action::TOOL_ERASER_TYPE, this->toolHandler->getEraserType());
    }
    notifyStyleBars();
}

auto Control::getLineStyleToSelect() -> std::optional<string> const {
    std::optional<std::string> style;
    if (auto* tool = toolHandler->getActiveTool(); tool->getToolType() == TOOL_PEN) {
        style = StrokeStyle::formatStyle(tool->getLineStyle());
    }

    if (!win) {
        return style;
    }

    const EditSelection* sel = win->getXournal()->getSelection();
    if (!sel) {
        return style;
    }

    bool isFirstPenStrokeElement = true;
    std::optional<std::string> previous_style;

    // Todo(cpp20) Replace with std::ranges::filter_view and for_first_then_for_each
    for (const Element* e: sel->getElementsView()) {
        if (e->getType() == ELEMENT_STROKE) {
            const auto* s = dynamic_cast<const Stroke*>(e);

            if (s->getToolType().hasLineStyle()) {
                style = StrokeStyle::formatStyle(s->getLineStyle());

                if (isFirstPenStrokeElement) {
                    previous_style = style;
                    isFirstPenStrokeElement = false;
                } else {
                    if (style != previous_style) {
                        return std::nullopt;
                    }
                }
            }
        } else if (e->getType() == ELEMENT_SHAPE) {
            style = StrokeStyle::formatStyle(static_cast<const Shape*>(e)->getStyle().lineStyle);

            if (isFirstPenStrokeElement) {
                previous_style = style;
                isFirstPenStrokeElement = false;
            } else if (style != previous_style) {
                return std::nullopt;
            }
        }
    }

    return style;
}

void Control::toolColorChanged() {
    if (this->actionDB) {
        this->actionDB->setActionState(Action::TOOL_COLOR, getToolHandler()->getColorMaskAlpha());
    }
    if (auto* c = getCursor()) {
        c->updateCursor();
    }
    if (statusLine) {
        statusLine->updateTool();
    }
    notifyStyleBars();
}

void Control::recolorSelectedTexImages(Color color) {
    if (!this->win) {
        return;
    }
    XournalView* xournal = this->win->getXournal();
    EditSelection* sel = xournal ? xournal->getSelection() : nullptr;
    if (!sel) {
        return;
    }

    std::vector<TexImage*> targets;
    for (const Element* e: sel->getElementsView()) {
        if (e->getType() == ELEMENT_TEXIMAGE) {
            targets.push_back(const_cast<TexImage*>(static_cast<const TexImage*>(e)));
        }
    }
    if (targets.empty()) {
        return;
    }

    if (latexRecolorCancellable) {
        g_cancellable_cancel(latexRecolorCancellable.get());
    }
    latexRecolorCancellable.reset(g_cancellable_new(), xoj::util::adopt);
    LatexController::recolorTexImages(this, sel->getSourcePage(), sel->getSourceLayer(), std::move(targets), color,
                                      latexRecolorCancellable);
}

void Control::changeColorOfSelection() {
    if (this->win && toolHandler->hasCapability(TOOL_CAP_COLOR)) {
        EditSelection* sel = this->win->getXournal()->getSelection();
        if (sel) {
            const Color color = toolHandler->getColor();
            undoRedo->addUndoAction(sel->setColor(color));
            recolorSelectedTexImages(color);
        }

        TextEditor* edit = getTextEditor();

        // A label editor is only open with a select tool: the palette colours its text with any of them
        if (edit != nullptr &&
            (this->toolHandler->getToolType() == TOOL_TEXT || this->toolHandler->getToolType() == TOOL_SMART_SELECT ||
             edit->getLabelShape() != nullptr)) {
            // Todo move into selection
            edit->setColor(toolHandler->getColor());
        }
    }
}

void Control::showSettings() {
    // What the dialog changes reaches the parts of the application through Settings::onChange()
    auto dlg = xoj::popup::PopupWindowWrapper<SettingsDialog>(
            this->gladeSearchPath, settings, this,
            std::vector<fs::path>{Util::getBuiltInPaletteDirectoryPath(), Util::getCustomPaletteDirectoryPath()});
    dlg.show(GTK_WINDOW(this->win->getWindow()));
}

void Control::onSettingsChanged(SettingsGroup changed) {
    if (intersects(changed, SettingsGroup::Autosave)) {
        enableAutosave(settings->isAutosaveEnabled());
    }
    if (intersects(changed, SettingsGroup::WindowTitle)) {
        updateWindowTitle();
    }
    if (intersects(changed, SettingsGroup::Cursor)) {
        getCursor()->updateCursor();
    }
    if (intersects(changed, SettingsGroup::Input)) {
        toolHandler->loadButtonSettings();
        actionDB->setActionState(Action::TOGGLE_TOUCH_DRAWING, settings->getTouchDrawingEnabled());
    }
    if (intersects(changed, SettingsGroup::PagePairs)) {
        win->getXournal()->layoutPages();
        scrollHandler->scrollToPage(getCurrentPageNo());
        actionDB->setActionState(Action::PAIRED_PAGES_OFFSET, settings->getPairsOffset());
    }
}

/// An untitled document. It gets a file of its own when it is first saved, wherever its contents come from
static std::unique_ptr<Document> createNewDocument(Control* ctrl,
                                                   const std::optional<PageTemplateSettings>& pageTemplate = {}) {
    auto newDoc = std::make_unique<Document>(ctrl);
    ctrl->addDefaultPage(pageTemplate, newDoc.get());
    return newDoc;
}

void Control::newFile() {
    this->close(
            [ctrl = this](bool closed) {
                if (closed) {
                    ctrl->replaceDocument(createNewDocument(ctrl), -1);
                }
            },
            true);
}

/**
 * Check if this is an autosave file, return false in this case and display a user instruction
 */
static auto shouldFileOpen(fs::path const& filepath, GtkWindow* win) -> bool {
    auto basePath = Util::getCacheSubfolder("");
    auto isChild = Util::isChildOrEquivalent(filepath, basePath);
    if (isChild) {
        string msg = FS(_F("Do not open Autosave files. They may will be overwritten!\n"
                           "Copy the files to another folder.\n"
                           "Files from Folder {1} cannot be opened.") %
                        basePath.u8string());
        XojMsgBox::showErrorToUser(win, msg);
    }
    return !isChild;
}

void Control::askToOpenFile() {
    /**
     * Question: in case the current file has not been saved yet, do we want:
     *      1. First ask to save it, save it or discard it and then show the FileChooserDialog to open a new file
     *      2. First show the FileChooserDialog, and if a valid file has been selected and successfully opened, ask to
     *         save or discard the current file
     * For now, this implements option 1.
     */
    this->close([ctrl = this](bool closed) {
        if (closed) {
            xoj::OpenDlg::showOpenFileDialog(
                    ctrl->getGtkWindow(), ctrl->settings, ctrl->aliveFlag.bind([ctrl](fs::path path) {
                        g_message("%s", (_F("file: {1}") % path.string()).c_str());
                        ctrl->openFileWithoutSavingTheCurrentDocument(std::move(path), false, -1, [](bool) {});
                    }));
        }
    });
}

void Control::replaceDocument(std::unique_ptr<Document> doc, int scrollToPage) {
    this->closeDocument();

    fs::path filepath = doc->getFilepath();

    if (this->guiLoadBenchmark) {
        // Opening a PDF, a picture or a template creates a new unsaved document, so its
        // document filepath intentionally differs from the source.
        if (filepath == this->guiLoadBenchmark->filepath || doc->getMadeFrom() == this->guiLoadBenchmark->filepath ||
            Util::hasPdfFileExt(this->guiLoadBenchmark->filepath)) {
            this->guiLoadBenchmark->documentInstalled = true;
        } else {
            this->guiLoadBenchmark.reset();
        }
    }

    this->doc->lock();
    *this->doc = *doc;  // This calls fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE). No need to fire it again
    this->doc->unlock();

    setEmergencyDocument(this->doc);

    // Set folder as last save path, so the next save will be at the current document location
    // This is important because of the new .xopp format, where Xournal .xoj handled as import,
    // not as file to load
    if (!filepath.empty()) {
        settings->setLastSavePath(filepath.parent_path());
    }

    fileLoaded(scrollToPage);
}

static auto formatErrorMessages(const std::vector<std::string>& errorMessages) -> std::string {
    // Deduplicate identical repeated messages
    std::vector<std::string> deduplicated;

    for (std::size_t i = 0; i < errorMessages.size();) {
        std::size_t j = i + 1;
        while (j < errorMessages.size() && errorMessages[j] == errorMessages[i]) {
            ++j;
        }
        const std::size_t count = j - i;

        deduplicated.emplace_back(StringUtils::markup_escape(errorMessages[i]));
        if (count == 2) {
            deduplicated.emplace_back(deduplicated.back());
        } else if (count > 2) {
            deduplicated.emplace_back(FS(_F("<i>Above error repeated {1} times</i>") % (count - 1)));
        }

        i = j;
    }

    // Remove middle messages if the list is still too long
    constexpr std::size_t MAX_MESSAGE_COUNT = 12;
    if (deduplicated.size() > MAX_MESSAGE_COUNT) {
        constexpr std::size_t BEFORE = MAX_MESSAGE_COUNT / 2;
        constexpr std::size_t AFTER = MAX_MESSAGE_COUNT - BEFORE - 1;  // reserve one line for the overflow indication
        deduplicated[BEFORE] =
                FS(_F("<i>&lt;{1} more lines of error messages&gt;</i>") % (deduplicated.size() - (BEFORE + AFTER)));
        deduplicated.erase(deduplicated.begin() + BEFORE + 1, deduplicated.end() - AFTER);
    }

    if (deduplicated.empty()) {
        return "";
    }

    // Todo(C++23): use std::views::join_with
    std::size_t totalSize = deduplicated.size() - 1;  // for '\n' characters
    for (auto& str: deduplicated) {
        totalSize += str.size();
    }
    std::string result;
    result.reserve(totalSize);
    result.append(deduplicated.front());
    for (auto it = deduplicated.begin() + 1; it != deduplicated.end(); ++it) {
        result.append('\n' + *it);
    }
    return result;
}

/**
 * Copies an emergency save or autosave which did not load cleanly, with the images stored next to it, to the
 * configuration folder.
 * The name comes from the time the file was written, so that offering it again does not copy it again.
 * @return A sentence (Pango markup) for the error message, saying where the copy is
 */
static auto keepRecoveryCopy(const fs::path& file) -> std::string {
    std::error_code ec;
    const auto written = fs::last_write_time(file, ec);
    const auto age = std::chrono::duration_cast<std::chrono::seconds>(fs::file_time_type::clock::now() - written);
    GDateTime* now = g_date_time_new_now_local();
    GDateTime* then = g_date_time_add_seconds(now, ec ? 0.0 : -static_cast<double>(age.count()));
    auto stamp = xoj::util::OwnedCString::assumeOwnership(g_date_time_format(then, "%Y-%m-%d_%H-%M-%S"));
    g_date_time_unref(then);
    g_date_time_unref(now);

    const bool isEmergencySave = file == Util::getConfigFile("emergencysave.xopp");
    const fs::path copy = Util::getConfigFile((isEmergencySave ? "emergencysave-" : "autosave-") +
                                              std::string(stamp.get()) + ".xopp");
    ec.clear();
    if (!fs::exists(copy, ec)) {
        const std::u8string prefix = file.filename().u8string() + u8".";
        for (const auto& entry: fs::directory_iterator(file.parent_path(), ec)) {
            if (const auto name = entry.path().filename().u8string(); name.starts_with(prefix)) {
                std::error_code copyError;
                fs::copy_file(entry.path(), (fs::path(copy) += u8".") += name.substr(prefix.size()), copyError);
            }
        }
        fs::copy_file(file, copy, ec);
    }
    if (ec) {
        g_warning("Could not copy the recovery file: %s", ec.message().c_str());
        return FS(_F("Could not keep a copy of the recovery file. Copy it yourself before saving: {1}") %
                  StringUtils::markup_escape(std::string(char_cast(file.u8string()))));
    }
    return FS(_F("A copy of the recovery file has been kept: {1}") %
              StringUtils::markup_escape(std::string(char_cast(copy.u8string()))));
}

void Control::openXoppFile(fs::path filepath, int scrollToPage, std::function<void(bool)> callback,
                           std::optional<fs::path> restoredDocument) {
    std::unique_ptr<Document> doc{};
    std::optional<MissingPdfData> missingPdf{};
    int fileVersion{};
    std::vector<std::string> errorMessages{};

    try {
        LoadHandler loadHandler(&errorMessages);
        doc = loadHandler.loadDocument(filepath);

        if (!loadHandler.getMissingPdfFilename().empty() || loadHandler.isAttachedPdfMissing()) {
            missingPdf = {loadHandler.isAttachedPdfMissing(), loadHandler.getMissingPdfFilename()};
        }
        fileVersion = loadHandler.getFileVersion();
    } catch (std::exception& e) {
        g_warning("LoadHandler failed to load document: %s", e.what());

        std::string msg = FS(_F("Error opening file \"{1}\".\n\n"
                                "<tt>{2}</tt>\n<b>{3}</b>") %
                             Util::toDisplayName(filepath) % formatErrorMessages(errorMessages) % e.what());
        if (restoredDocument) {
            msg += "\n\n" + keepRecoveryCopy(filepath);
        }
        XojMsgBox::showMarkupMessageToUser(this->getGtkWindow(), msg, "", GTK_MESSAGE_ERROR);
        callback(false);
        return;
    }

    auto afterOpen = [ctrl = this, missingPdf = std::move(missingPdf), errorMessages = std::move(errorMessages),
                      doc = std::move(doc), filepath, scrollToPage, restoredDocument]() mutable {
        if (restoredDocument) {
            doc->setFilepath(*restoredDocument);  // Before the window hears of it: the file is the program's own
            if (!restoredDocument->empty()) {
                // WorkRecovery already warned if the document was newer than the autosave; track changes from now on
                doc->setDiskFingerprint(Util::FileFingerprint::read(*restoredDocument));
            }
        }
        ctrl->replaceDocument(std::move(doc), scrollToPage);

        if (!errorMessages.empty()) {
            std::string msg =
                    FS(_F("There were some errors while loading the file. Some information might have been lost. "
                          "Do not overwrite your old file unless you are sure everything you need was loaded "
                          "correctly.\n\n"
                          "Error messages:\n<tt>{1}</tt>") %
                       formatErrorMessages(errorMessages));
            if (restoredDocument) {
                msg += "\n\n" + keepRecoveryCopy(filepath);
            }
            XojMsgBox::showMarkupMessageToUser(ctrl->getGtkWindow(), msg, "", GTK_MESSAGE_WARNING);
        }

        if (missingPdf && (missingPdf->wasPdfAttached || !missingPdf->missingFileName.empty())) {
            // give the user a second chance to select a new PDF filepath, or to discard the PDF
            ctrl->promptMissingPdf(missingPdf.value(),
                                   restoredDocument && !restoredDocument->empty() ? *restoredDocument : filepath);
        }

        if (!restoredDocument) {
            ctrl->workRecovery->offerFor(filepath);
        }
    };

    if (fileVersion > FILE_FORMAT_VERSION) {
        enum { YES = 1, NO };
        std::vector<XojMsgBox::Button> buttons = {{_("Yes"), YES}, {_("No"), NO}};
        XojMsgBox::askQuestion(
                this->getGtkWindow(), _("File version mismatch"),
                _("The file being loaded has a file format version newer than the one currently supported by this "
                  "version of Xournal++, so it may not load properly. Open anyways?"),
                buttons,
                aliveFlag.bind(
                        [afterOpen = std::move(afterOpen), callback = std::move(callback)](int response) mutable {
                            if (response == YES) {
                                afterOpen();
                                callback(true);
                            } else {
                                callback(false);
                            }
                        }));
    } else {
        afterOpen();
        callback(true);
    }
}

bool Control::openPdfFile(fs::path filepath, bool attachToDocument, int scrollToPage) {
    (void)attachToDocument;
    this->getCursor()->setCursorBusy(true);
    auto doc = std::make_unique<Document>(this);
    // Pure-embed policy: PDFs opened into Xournal++ are always embedded in the .xopp container.
    bool success = doc->readPdf(filepath, /*initPages=*/true, true);
    if (success) {
        this->replaceDocument(std::move(doc), scrollToPage);
    } else {
        std::string msg =
                FS(_F("Error reading PDF file \"{1}\"\n{2}") % Util::toDisplayName(filepath) % doc->getLastErrorMsg());
        XojMsgBox::showErrorToUser(this->getGtkWindow(), msg);
    }
    this->getCursor()->setCursorBusy(false);
    return success;
}

bool Control::openPngFile(fs::path filepath, bool attachToDocument, int scrollToPage) {
    this->getCursor()->setCursorBusy(true);

    // Before anything is replaced: the file may be damaged
    BackgroundImage img;
    GError* error = nullptr;
    img.loadFile(filepath, &error);
    if (error) {
        std::string msg = FS(_F("Error reading PNG file \"{1}\"") % Util::toDisplayName(filepath));
        XojMsgBox::showErrorToUser(this->getGtkWindow(), msg);
        g_error_free(error);
        this->getCursor()->setCursorBusy(false);
        return false;
    }

    // The picture is the background of a new document. It is only read: the document has no file yet
    auto newDoc = createNewDocument(this);
    newDoc->setMadeFrom(std::move(filepath));
    PageRef page = newDoc->getPage(0);
    page->setBackgroundImage(std::move(img));
    page->setBackgroundType(PageType(PageTypeFormat::Image));

    // Apply correct page size
    GdkPixbuf* pixbuf = page->getBackgroundImage().getPixbuf();
    if (pixbuf) {
        page->setSize(gdk_pixbuf_get_width(pixbuf), gdk_pixbuf_get_height(pixbuf));
    } else {
        g_warning("PageBackgroundChangeController::setPageImageBackground(): Page with image background but nullptr "
                  "pixbuf");
    }

    this->replaceDocument(std::move(newDoc), -1);
    this->getCursor()->setCursorBusy(false);
    return true;
}

bool Control::openXoptFile(fs::path filepath) {
    auto pageTemplate = Util::readString(filepath);
    if (!pageTemplate) {
        // Unable to read the template from the file
        // Error message has already been displayed
        return false;
    }

    PageTemplateSettings model;
    if (!model.parse(*pageTemplate)) {
        const auto msg = FS(_F("Error reading template file \"{1}\"") % Util::toDisplayName(filepath));
        XojMsgBox::showErrorToUser(this->getGtkWindow(), msg);
        return false;
    }

    auto newDoc = createNewDocument(this, model);
    newDoc->setMadeFrom(std::move(filepath));
    this->replaceDocument(std::move(newDoc), -1);
    return true;
}

void Control::openFileWithoutSavingTheCurrentDocument(fs::path filepath, bool attachToDocument, int scrollToPage,
                                                      std::function<void(bool)> callback) {
    if (const char* mode = g_getenv("XOPP_BENCHMARK_GUI_LOAD"); !filepath.empty() && mode != nullptr && *mode != '\0') {
        this->guiLoadBenchmark =
                GuiLoadBenchmark{g_get_monotonic_time(), filepath, false, g_strcmp0(mode, "quit") == 0};
    } else {
        this->guiLoadBenchmark.reset();
    }

    if (filepath.empty()) {
        this->replaceDocument(createNewDocument(this), -1);
        callback(true);
        return;
    }

    // A file which cannot be opened leaves the open document as it is. Only at the start of the program there is none:
    // an empty one is created then, to avoid ever being in a "no document" state.
    callback = [this, callback = std::move(callback)](bool opened) {
        this->doc->lock_shared();
        const bool noDocument = this->doc->getPageCount() == 0;
        this->doc->unlock_shared();
        if (!opened && noDocument) {
            this->replaceDocument(createNewDocument(this), -1);
        }
        callback(opened);
    };

    if (std::error_code err; !fs::exists(filepath, err)) {
        std::string message = err ? FS(_F("Failed to determine if path exists \"{1}\": {2}") %
                                       Util::toDisplayName(filepath) % err.message()) :
                                    FS(_F("That file does not exist:\n\"{1}\"") % Util::toDisplayName(filepath));
        XojMsgBox::showErrorToUser(getGtkWindow(), message);
        callback(false);
        return;
    }

    if (Util::hasTemplateFileExt(filepath)) {
        callback(this->openXoptFile(std::move(filepath)));
        return;
    }

    if (Util::hasPngFileExt(filepath)) {
        callback(this->openPngFile(std::move(filepath), attachToDocument, scrollToPage));
        return;
    }

    if (Util::hasPdfFileExt(filepath)) {
        if (!attachToDocument && this->settings->isAutoloadPdfXoj()) {
            const std::vector<std::string> exts = {".xopp", ".xoj", ".pdf.xopp", ".pdf.xoj"};
            fs::path root = filepath;
            Util::clearExtensions(root, ".pdf");
            for (const std::string& ext: exts) {
                fs::path f = root;
                f += ext;
                if (fs::exists(f)) {
                    this->openXoppFile(std::move(f), scrollToPage, std::move(callback));
                    return;
                }
            }
        }
        callback(this->openPdfFile(std::move(filepath), attachToDocument, scrollToPage));
        return;
    }

    this->openXoppFile(std::move(filepath), scrollToPage, std::move(callback));
}

void Control::reportFirstPageRendered() {
    if (!this->guiLoadBenchmark || !this->guiLoadBenchmark->documentInstalled) {
        return;
    }

    const double durationMs = static_cast<double>(g_get_monotonic_time() - this->guiLoadBenchmark->startedUs) / 1000.0;
    const bool quitAfterReport = this->guiLoadBenchmark->quitAfterReport;
    const auto peakRssKiB = getPeakRssKiBForBenchmark();
    std::error_code error;
    const auto fileBytes = fs::file_size(this->guiLoadBenchmark->filepath, error);

    this->doc->lock_shared();
    const auto pageCount = this->doc->getPageCount();
    this->doc->unlock_shared();

    const std::string peakRss = peakRssKiB ? std::to_string(*peakRssKiB) : "null";
    const std::string bytes = error ? "null" : std::to_string(fileBytes);
    g_message("XOPP_GUI_LOAD_RESULT {\"duration_ms\":%.3f,\"peak_rss_kib\":%s,\"file_bytes\":%s,"
              "\"page_count\":%" G_GSIZE_FORMAT "}",
              durationMs, peakRss.c_str(), bytes.c_str(), static_cast<gsize>(pageCount));
    this->guiLoadBenchmark.reset();

    if (quitAfterReport) {
        g_idle_add(
                +[](gpointer application) -> gboolean {
                    g_application_quit(G_APPLICATION(application));
                    return G_SOURCE_REMOVE;
                },
                this->gtkApp);
    }
}

void Control::openFile(fs::path filepath, std::function<void(bool)> callback, int scrollToPage, bool forceOpen) {
    if (filepath.empty() || (!forceOpen && !shouldFileOpen(filepath, getGtkWindow()))) {
        callback(false);
        return;
    }

    this->close(
            [ctrl = this, filepath = std::move(filepath), cb = std::move(callback), scrollToPage](bool closed) mutable {
                if (closed) {
                    ctrl->openFileWithoutSavingTheCurrentDocument(std::move(filepath), false, scrollToPage,
                                                                  std::move(cb));
                } else {
                    cb(false);
                }
            },
            false, true, forceOpen);
}

void Control::fileLoaded(int scrollToPage) {
    this->doc->lock_shared();
    auto filepath = this->doc->getEvMetadataFilename();
    this->doc->unlock_shared();

    if (!filepath.empty()) {
        auto md = MetadataManager::getForFile(filepath);
        if (md) {
            if (scrollToPage >= 0) {
                md->page = scrollToPage;
            }
            loadMetadata(*md);
        } else if (scrollToPage >= 0) {
            // Nothing is remembered about this file, but a page was asked for. Later, when the pages are laid out.
            Util::execInUiThread([this, alive = aliveFlag.token(), page = as_unsigned(scrollToPage)]() {
                if (alive && this->win) {
                    scrollHandler->scrollToPage(page);
                }
            });
        }
        RecentManager::addRecentFileFilename(filepath);

        if (settings->getForceZoomToFitOnLoad()) {
            zoom->updateZoomFitValue();
            zoom->setZoomFitMode(true);
        }

    } else {
        zoom->updateZoomFitValue();
        zoom->setZoomFitMode(true);
    }

    updateWindowTitle();
    win->getXournal()->forceUpdatePagenumbers();
    getCursor()->updateCursor();
    updatePageActions();
    win->focusCanvasAfterLoad();
}

enum class MissingPdfDialogOptions : gint { USE_PROPOSED, SELECT_OTHER, REMOVE, CANCEL };

void Control::promptMissingPdf(Control::MissingPdfData& missingPdf, const fs::path& filepath) {
    const fs::path& missingFilePath = missingPdf.missingFileName;

    // create error message
    std::string parentFolderPath;
    std::string filename;
#if defined(WIN32)
    parentFolderPath = missingFilePath.parent_path().string();
    filename = missingFilePath.filename().string();
#else
    // since POSIX systems detect the whole Windows path as a filename, this checks whether missingFilePath
    // contains a Windows path
    std::regex regex(R"([A-Z]:\\(?:.*\\)*(.*))");
    std::cmatch matchInfo;

    if (std::regex_match(missingFilePath.filename().string().c_str(), matchInfo, regex) && matchInfo[1].matched) {
        parentFolderPath = missingFilePath.filename().string();
        filename = matchInfo[1].str();
    } else {
        parentFolderPath = missingFilePath.parent_path().string();
        filename = missingFilePath.filename().string();
    }
#endif
    std::string msg;
    if (missingPdf.wasPdfAttached) {
        msg = FS(_F("The attached background file could not be found. It might have been moved, "
                    "renamed or deleted."));
    } else {
        msg = FS(_F("The background file \"{1}\" could not be found. It might have been moved, renamed or "
                    "deleted.\nIt was last seen at: \"{2}\"") %
                 filename % parentFolderPath);
    }

    // try to find file in current directory
    auto proposedPdfFilepath = filepath.parent_path() / filename;
    bool proposePdfFile = !missingPdf.wasPdfAttached && !filename.empty() && fs::exists(proposedPdfFilepath) &&
                          !fs::is_directory(proposedPdfFilepath);
    if (proposePdfFile) {
        msg += FS(_F("\nProposed replacement file: \"{1}\"") % Util::toDisplayName(proposedPdfFilepath));
    }

    // show the dialog
    std::vector<XojMsgBox::Button> buttons = {
            {_("Select another PDF"), static_cast<int>(MissingPdfDialogOptions::SELECT_OTHER)},
            {_("Remove PDF Background"), static_cast<int>(MissingPdfDialogOptions::REMOVE)},
            {_("Cancel"), static_cast<int>(MissingPdfDialogOptions::CANCEL)}};
    if (proposePdfFile) {
        buttons.insert(buttons.begin(),
                       {_("Use proposed PDF"), static_cast<int>(MissingPdfDialogOptions::USE_PROPOSED)});
    }
    XojMsgBox::askQuestion(this->getGtkWindow(), _("Missing PDF background file"), msg, buttons,
                           aliveFlag.bind(std::bind(&Control::missingPdfDialogResponseHandler, this,
                                                    proposedPdfFilepath, std::placeholders::_1)));
}

void Control::missingPdfDialogResponseHandler(fs::path proposedPdfFilepath, int responseId) {
    switch (static_cast<MissingPdfDialogOptions>(responseId)) {
        case MissingPdfDialogOptions::USE_PROPOSED:
            if (!proposedPdfFilepath.empty()) {
                this->pageBackgroundChangeController->changePdfPagesBackground(proposedPdfFilepath, true);
            }
            break;
        case MissingPdfDialogOptions::SELECT_OTHER:
            aliveFlag.post([this]() {
                xoj::OpenDlg::showAnnotatePdfDialog(
                        getGtkWindow(), settings, aliveFlag.bind([this](fs::path path, bool attachPdf) {
                            if (!path.empty()) {
                                this->pageBackgroundChangeController->changePdfPagesBackground(path, attachPdf);
                            }
                        }));
            });
            break;
        case MissingPdfDialogOptions::REMOVE:
            this->pageBackgroundChangeController->applyBackgroundToAllPages(
                    PageType(PageTypeFormat::Plain),
                    [](const XojPage& page) { return page.getBackgroundType().isPdfPage(); });
            break;
        default:
            break;
    }
}

void Control::loadMetadata(MetadataEntry md) {
    // Later, when the document is processed. The application or its window may be closed by then.
    aliveFlag.post([this, md = std::move(md)]() {
        if (!this->win) {
            return;
        }
        if (zoom->isZoomPresentationMode()) {
            setViewPresentationMode(true);
        } else if (zoom->isZoomFitMode()) {
            zoom->updateZoomFitValue();
            zoom->setZoomFitMode(true);
        } else {
            zoom->setZoomFitMode(false);
            zoom->setZoom(md.zoom * zoom->getZoom100Value());
        }
        scrollHandler->scrollToPage(as_unsigned(md.page));
    });
}

void Control::askToAnnotatePdf() {
    this->close([ctrl = this](bool closed) {
        if (closed) {
            xoj::OpenDlg::showAnnotatePdfDialog(ctrl->getGtkWindow(), ctrl->settings,
                                                ctrl->aliveFlag.bind([ctrl](fs::path path, bool attachPdf) {
                                                    if (!path.empty()) {
                                                        ctrl->openPdfFile(std::move(path), attachPdf, -1);
                                                    }
                                                }));
        }
    });
}

void Control::print() { showPrintDialog({}); }

void Control::printSelectedPages() { showPrintDialog(getSelectedPageIndices()); }

void Control::showPrintDialog(const std::vector<size_t>& preselectedPages) {
    cancelPrintSession();
    OutputSource source = handToOutput();
    this->doc->lock_shared();
    const size_t currentPage = getCurrentPageNo();
    this->doc->unlock_shared();
    this->printSession = PrintHandler::print(std::move(source), this->getGladeSearchPath(), this->settings, currentPage,
                                             preselectedPages, this->getGtkWindow());
}

void Control::block(const string& name) {
    this->blockers.push_back(name);
    if (this->blockers.size() > 1 || !this->win) {
        return;
    }

    // Disable all gui Control, to get full control over the application
    win->setDynamicallyGeneratedSubmenuDisabled(true);
    actionDB->setBlocked(true);
    commands->setBlocked(true);
    getCursor()->setCursorBusy(true);
    disableSidebarTmp(true);

    this->statusbar = this->win->get("statusbar");
    this->lbState = GTK_LABEL(this->win->get("lbState"));
    this->pgState = GTK_PROGRESS_BAR(this->win->get("pgState"));

    gtk_label_set_text(this->lbState, name.c_str());
    gtk_widget_set_visible(this->statusbar, true);

    this->maxState = 100;
}

void Control::unblock(const std::string& name) {
    const auto ended = std::find(this->blockers.begin(), this->blockers.end(), name);
    if (ended == this->blockers.end()) {
        return;
    }
    this->blockers.erase(ended);
    if (!this->blockers.empty()) {
        // The status bar names a job which is not done yet
        if (this->lbState) {
            gtk_label_set_text(this->lbState, this->blockers.front().c_str());
        }
        return;
    }

    if (this->win) {
        this->win->setDynamicallyGeneratedSubmenuDisabled(false);
        actionDB->setBlocked(false);
        commands->setBlocked(false);
        getCursor()->setCursorBusy(false);
        disableSidebarTmp(false);

        gtk_widget_set_visible(this->statusbar, false);
    }

    if (!this->waitingCloses.empty()) {
        // Later, so that the job that just ended is done with the window first
        aliveFlag.post([waiting = std::exchange(this->waitingCloses, {}), this]() {
            for (const auto& w: waiting) {
                this->close(w.callback, w.allowDestroy, w.allowCancel, w.forceClose);
            }
        });
    }
    // After the closes, which were asked for first
    for (auto& fn: std::exchange(this->waitingForUnblock, {})) {
        aliveFlag.post(std::move(fn));
    }
}

void Control::cancelWaitingCloses() {
    for (auto& w: std::exchange(this->waitingCloses, {})) {
        if (w.allowCancel) {
            w.callback(false);
        } else {
            this->waitingCloses.emplace_back(std::move(w));
        }
    }
}

void Control::setMaximumState(size_t max) { this->maxState = max; }

void Control::setCurrentState(size_t state) {
    aliveFlag.post([state, this]() {
        if (!this->pgState || this->maxState == 0) {
            return;
        }
        gtk_progress_bar_set_fraction(this->pgState,
                                      static_cast<gdouble>(state) / static_cast<gdouble>(this->maxState));
    });
}

void Control::showFontDialog() {
    if (!this->win) {
        return;
    }
    this->actionDB->enableAction(Action::SELECT_FONT, false);  // Only one dialog
    if (fontDialogCancellable) {
        g_cancellable_cancel(fontDialogCancellable.get());
    }
    fontDialogCancellable.reset(g_cancellable_new(), xoj::util::adopt);

    xoj::util::GObjectSPtr<GtkFontDialog> dlg(gtk_font_dialog_new(), xoj::util::adopt);
    gtk_font_dialog_set_title(dlg.get(), _("Select font"));
    gtk_font_dialog_set_modal(dlg.get(), true);

    struct FontDialogState {
        xoj::util::AliveToken alive;
        Control* self;
    };

    PangoFontDescription* initialFont = pango_font_description_from_string(settings->getFont().asString().c_str());
    gtk_font_dialog_choose_font(
            dlg.get(), getGtkWindow(), initialFont, fontDialogCancellable.get(),
            +[](GObject* source, GAsyncResult* res, gpointer data) {
                std::unique_ptr<FontDialogState> state(static_cast<FontDialogState*>(data));
                xoj::util::GErrorGuard err{};
                PangoFontDescription* chosen =
                        gtk_font_dialog_choose_font_finish(GTK_FONT_DIALOG(source), res, xoj::util::out_ptr(err));
                if (!state->alive) {
                    if (chosen) {
                        pango_font_description_free(chosen);
                    }
                    return;
                }
                auto* self = state->self;
                if (chosen) {
                    auto font = xoj::util::OwnedCString::assumeOwnership(pango_font_description_to_string(chosen));
                    pango_font_description_free(chosen);
                    self->actionDB->fireChangeActionState(Action::FONT, font.get());
                } else if (err && !g_error_matches(err.get(), GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
                           !g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
                    g_warning("Select font dialog error: %s", err->message);
                }
                self->fontDialogCancellable.reset();
                self->actionDB->enableAction(Action::SELECT_FONT, true);
            },
            new FontDialogState{aliveFlag.token(), this});
    pango_font_description_free(initialFont);
}

void Control::beginColorPick() {
    if (auto* xournal = win ? win->getXournal() : nullptr) {
        xournal->cancelActiveToolInput();
        xournal->beginColorPick();
        if (auto* overlay = win->getToastOverlay()) {
            AdwToast* toast = adw_toast_new(_("Click the page to pick a color (Esc cancels)"));
            adw_toast_set_timeout(toast, 3);
            adw_toast_overlay_add_toast(overlay, toast);
        }
    }
}

void Control::showColorChooserDialog() {
    if (!this->win) {
        return;
    }
    this->actionDB->enableAction(Action::SELECT_COLOR, false);  // Only one dialog
    if (colorDialogCancellable) {
        g_cancellable_cancel(colorDialogCancellable.get());
    }
    colorDialogCancellable.reset(g_cancellable_new(), xoj::util::adopt);

    xoj::util::GObjectSPtr<GtkColorDialog> dlg(gtk_color_dialog_new(), xoj::util::adopt);
    gtk_color_dialog_set_title(dlg.get(), _("Select color"));
    gtk_color_dialog_set_modal(dlg.get(), true);
    gtk_color_dialog_set_with_alpha(dlg.get(), false);

    struct ColorDialogState {
        xoj::util::AliveToken alive;
        Control* self;
    };

    GdkRGBA c = Util::argb_to_GdkRGBA(toolHandler->getColor());
    gtk_color_dialog_choose_rgba(
            dlg.get(), getGtkWindow(), &c, colorDialogCancellable.get(),
            +[](GObject* source, GAsyncResult* res, gpointer data) {
                std::unique_ptr<ColorDialogState> state(static_cast<ColorDialogState*>(data));
                xoj::util::GErrorGuard err{};
                GdkRGBA* chosen =
                        gtk_color_dialog_choose_rgba_finish(GTK_COLOR_DIALOG(source), res, xoj::util::out_ptr(err));
                if (!state->alive) {
                    if (chosen) {
                        gdk_rgba_free(chosen);
                    }
                    return;
                }
                auto* self = state->self;
                if (chosen) {
                    GdkRGBA color = *chosen;
                    gdk_rgba_free(chosen);
                    self->actionDB->fireChangeActionState(Action::TOOL_COLOR, Util::GdkRGBA_to_rgb(color));
                } else if (err && !g_error_matches(err.get(), GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
                           !g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
                    g_warning("Select color dialog error: %s", err->message);
                }
                self->colorDialogCancellable.reset();
                self->actionDB->enableAction(Action::SELECT_COLOR, true);
            },
            new ColorDialogState{aliveFlag.token(), this});
}

void Control::setUncommittedChange(bool uncommitted) {
    const bool wasChanged = this->undoRedo->isChanged();
    this->undoRedo->setUncommittedChange(uncommitted);
    if (this->undoRedo->isChanged() != wasChanged) {
        updateWindowTitle();
    }
}

void Control::updateWindowTitle() {
    if (!this->win) {
        return;
    }
    std::string title{};  ///< Actually a UTF-8 string
    std::string headerTitle{};
    std::string headerSubtitle{};

    this->doc->lock_shared();
    const fs::path& refPath = doc->getFilepath().empty() ? doc->getPdfFilepath() : doc->getFilepath();
    if (refPath.empty()) {
        title = _("Unsaved Document");
    } else {
        if (settings->isPageNumberInTitlebarShown()) {
            title = "[" + std::to_string(getCurrentPageNo() + 1) + "/" + std::to_string(doc->getPageCount()) + "]  ";
        }
        if (undoRedo->isChanged()) {
            title += "*";
        }

        const std::string filename = Util::toDisplayName(refPath.filename());
        std::string folder = Util::toDisplayName(refPath.parent_path());
        if (settings->isFilepathInTitlebarShown()) {
            title += "[" + folder + "] - ";
        }
        title += filename;

        headerTitle = filename;
        if (const char* home = g_get_home_dir(); home && folder.rfind(home, 0) == 0) {
            folder = "~" + folder.substr(strlen(home));
        }
        headerSubtitle = folder;
    }
    const bool changed = undoRedo->isChanged();
    this->doc->unlock_shared();

    if (headerTitle.empty()) {
        headerTitle = _("Unsaved Document");
    }
    if (changed) {
        headerTitle = "• " + headerTitle;
    }
    if (win) {
        win->setDocumentTitle(headerTitle, headerSubtitle);
    }

    title += " - Xournal++";

    gtk_window_set_title(getGtkWindow(), title.c_str());
}

static fs::path createExportFilePath(Document* doc, const Settings* settings) {
    doc->lock_shared();
    fs::path suggestedPath = doc->createSaveFoldername(settings->getLastSavePath());
    suggestedPath /=
            doc->createSaveFilename(Document::PDF, settings->getDefaultSaveName(), settings->getDefaultPdfExportName());
    doc->unlock_shared();
    return suggestedPath;
}

void Control::exportAsPdf() {
    this->settleForOutput();

    auto suggestedPath = createExportFilePath(this->doc, this->settings);

    auto callback = aliveFlag.bind([ctrl = this](std::optional<fs::path> out) {
        if (out) {
            auto* job = new PdfExportJob(ctrl, std::move(*out));
            ctrl->scheduler->addJob(job, JOB_PRIORITY_NONE);
            job->unref();
        }
    });

    xoj::SaveExportDialog::showExportFileDialog(this->getGtkWindow(), this->settings, std::move(suggestedPath),
                                                xoj::FileTypes::PDF, std::move(callback));
}

void Control::exportAs() { showExportDialog(std::nullopt); }

void Control::exportSelectedPages() { showExportDialog(getSelectedPageIndices()); }

void Control::showExportDialog(std::optional<std::vector<size_t>> preselectedPages) {
    this->settleForOutput();

    // First open the ExportDialog selecting the format and various parameters
    xoj::popup::PopupWindowWrapper<xoj::popup::ExportDialog> popup(
            this->getGladeSearchPath(), this->getCurrentPageNo() + 1, this->getDocument()->getPageCount(),
            this->getDocument()->hasPdf(), aliveFlag.bind([ctrl = this](std::unique_ptr<ExportParameters> params) {
                auto suggestedPath = createExportFilePath(ctrl->doc, ctrl->settings);
                const auto& filetype = params->format->getFileType();

                // Now ask the user for a file path
                xoj::SaveExportDialog::showExportFileDialog(
                        ctrl->getGtkWindow(), ctrl->settings, std::move(suggestedPath), filetype,
                        ctrl->aliveFlag.bind([ctrl, params = std::move(params)](std::optional<fs::path> p) mutable {
                            if (p) {
                                CustomExportJob::start(ctrl, std::move(p.value()), std::move(params));
                            }
                        }));
            }),
            this->getDocument(), this->getSettings(), std::move(preselectedPages));
    popup.show(this->getGtkWindow());
}

void Control::save(std::function<void(bool)> callback) { saveImpl(false, std::move(callback)); }

void Control::saveAs(std::function<void(bool)> callback) { saveImpl(true, std::move(callback)); }

void Control::saveImpl(bool saveAs, std::function<void(bool)> callback) {
    // clear selection before saving
    clearSelectionEndText();

    this->doc->lock_shared();
    fs::path filepath = this->doc->getFilepath();
    // The request is for this document, also if a dialog is answered after it has been replaced
    const uint64_t contentId = this->doc->getContentId();
    this->doc->unlock_shared();

    auto doSave = [ctrl = this, cb = callback, contentId](std::optional<fs::path> target) {
        // clear selection before saving
        ctrl->clearSelectionEndText();

        auto* job = new SaveJob(ctrl, std::move(cb), std::move(target), contentId);
        ctrl->scheduler->addJob(job, JOB_PRIORITY_URGENT);
        job->unref();
    };

    if (saveAs || filepath.empty()) {
        this->doc->lock_shared();
        auto suggestedPath = this->doc->createSaveFoldername(this->settings->getLastSavePath());
        suggestedPath /= this->doc->createSaveFilename(Document::XOPP, this->settings->getDefaultSaveName());
        this->doc->unlock_shared();
        xoj::SaveExportDialog::showSaveFileDialog(getGtkWindow(), settings, std::move(suggestedPath),
                                                  aliveFlag.bind([doSave = std::move(doSave), ctrl = this,
                                                                  cb = std::move(callback)](std::optional<fs::path> p) {
                                                      if (p && !p->empty()) {
                                                          ctrl->settings->setLastSavePath(p->parent_path());
                                                          doSave(std::move(p));
                                                      } else {
                                                          cb(false);
                                                      }
                                                  }));
    } else {
        doSave(std::nullopt);
    }
}

void Control::reportUnreadableSettings() {
    const auto& unreadable = this->settings->getUnreadableFile();
    if (!unreadable) {
        return;
    }
    const std::string msg =
            unreadable->copy.empty() ?
                    FS(_F("The settings file could not be read, so default settings are used. No copy of it could be "
                          "made, so changes to the settings are not saved: {1}") %
                       Util::toDisplayName(unreadable->file)) :
                    FS(_F("The settings file could not be read, so default settings are used. A copy of the file has "
                          "been kept: {1}") %
                       Util::toDisplayName(unreadable->copy));
    XojMsgBox::showMessageToUser(getGtkWindow(), msg, GTK_MESSAGE_WARNING);
}

auto Control::shouldReportAutosaveFailure(UndoRedoHandler::StateId state) -> bool {
    if (this->reportedAutosaveFailure == state) {
        return false;
    }
    this->reportedAutosaveFailure = state;
    return true;
}

void Control::resetSavedStatus(UndoRedoHandler::StateId savedState) {
    this->doc->lock_shared();
    auto filepath = this->doc->getFilepath();
    this->doc->unlock_shared();

    this->undoRedo->documentSaved(savedState);
    this->events->note(xoj::events::Event::SAVED);
    removeRestoredWork(filepath);

    bool autosavedSince = false;
    {
        // An autosave the UI thread has not heard of yet was written after this save
        std::lock_guard lock(this->autosaveFileMutex);
        autosavedSince = this->autosaveIsNews;
    }
    if (!autosavedSince || !this->undoRedo->isChanged()) {
        deleteLastAutosaveFile();
        // Going back to what was autosaved, but not saved, needs a new autosave
        this->undoRedo->documentAutosaved(savedState);
    }
    RecentManager::addRecentFileFilename(filepath);
    this->updateWindowTitle();
}

void Control::quit(bool allowCancel) {
    if (this->quitPending) {
        return;
    }
    this->quitPending = true;
    g_message("Quitting");
    auto afterClosed = [this, allowCancel](bool closed) {
        if (!closed) {
            this->quitPending = false;
            g_message("Closing document failed or cancelled");
            if (!allowCancel) {
                // Cancel is not allowed, and the user close or did not save
                // This is probably called from macOS, where the Application
                // now will be killed - therefore do an emergency save.
                emergencySave();
            }
        } else {
#ifdef ENABLE_AUDIO
            if (audioController) {
                audioController->stopRecording();
            }
#endif
            this->events->close();
            this->scheduler->lock();
            this->scheduler->removeAllJobs();
            this->scheduler->unlock();
            this->scheduler->stop();  // Finish current task. Must be called to finish pending saves.
            this->closeDocument();    // Must be done after all jobs has finished (Segfault on save/export)
            settings->save();
            if (gtkApp) {
                g_application_quit(G_APPLICATION(gtkApp));
            }
        }
    };

    this->close(std::move(afterClosed), true, allowCancel);
}

void Control::close(std::function<void(bool)> callback, const bool allowDestroy, const bool allowCancel,
                    const bool forceClose) {
    if (!this->blockers.empty()) {
        // A job is reading the document: closing it now would truncate the job's file, or crash
        this->waitingCloses.push_back({std::move(callback), allowDestroy, allowCancel, forceClose});
        return;
    }

    clearSelectionEndText();

    doc->lock_shared();
    auto const& file = doc->getEvMetadataFilename();
    doc->unlock_shared();
    metadata->storeMetadata(file, static_cast<int>(getCurrentPageNo()), zoom->getZoomReal());
    metadata->documentChanged();

    resetGeometryTool();

    this->restoredWorkDiscarded = false;

    bool safeToClose = forceClose || !undoRedo->isChanged();
    if (!safeToClose) {
        fs::path path = doc->getFilepath();
        const bool fileRemoved = !path.empty() && !fs::exists(path);
        const auto message = fileRemoved ? _("Document file was removed.") : _("This document is not saved yet.");
        const bool saveAs = fileRemoved || path.empty();
        const auto saveLabel = saveAs ? _("Save As...") : _("Save");

        enum { SAVE = 1, DISCARD, CANCEL };
        std::vector<XojMsgBox::Button> buttons = {{saveLabel, SAVE}, {_("Discard"), DISCARD}};
        if (allowCancel) {
            buttons.emplace_back(_("Cancel"), CANCEL);
        }
        XojMsgBox::askQuestion(getGtkWindow(), message, std::string(), std::move(buttons),
                               aliveFlag.bind([ctrl = this, saveAs, allowDestroy, allowCancel,
                                               callback = std::move(callback)](int response) {
                                   auto execAfter = [allowDestroy, ctrl, cb = callback](bool saved) {
                                       if (saved && allowDestroy) {
                                           ctrl->closeDocument();
                                       }
                                       cb(saved);
                                   };
                                   if (response == SAVE) {
                                       ctrl->saveImpl(saveAs, [ctrl, allowDestroy, allowCancel, cb = callback,
                                                               execAfter = std::move(execAfter)](bool saved) {
                                           // The canvas is not blocked while the file is written: finish what was
                                           // started meanwhile
                                           ctrl->clearSelectionEndText();
                                           if (saved && ctrl->undoRedo->isChanged()) {
                                               // Closing now would lose what was drawn or undone meanwhile, so ask
                                               // again
                                               ctrl->close(cb, allowDestroy, allowCancel);
                                               return;
                                           }
                                           execAfter(saved);
                                       });
                                       return;
                                   }
                                   bool safeToClose = response == DISCARD;
                                   ctrl->restoredWorkDiscarded = safeToClose;
                                   execAfter(safeToClose);
                               }),
                               SAVE);
    } else {
        if (allowDestroy) {
            this->closeDocument();
        }
        callback(true);
    }
}

void Control::closeDocument() {
    // A recolouring of formulas in this document must not commit into the next one
    if (this->latexRecolorCancellable) {
        g_cancellable_cancel(this->latexRecolorCancellable.get());
        this->latexRecolorCancellable.reset();
    }

    cancelPrintSession();

    if (this->restoredWorkDiscarded) {
        removeRestoredWork();
    }
    releaseRestoredWork();
    deleteLastAutosaveFile();  // The document was saved, or the user does not want it

    this->undoRedo->clearContents();

    this->doc->lock();
    // FIXME: there could potentially be a data race if a job requires the old document but runs after it is closed
    this->doc->clearDocument(true);
    this->doc->unlock();

    if (navHistory) {
        navHistory->reset();
    }

    this->undoRedoChanged();
}

void Control::showAbout() {
    auto popup = xoj::popup::PopupWindowWrapper<xoj::popup::AboutDialog>(this->gladeSearchPath);
    popup.show(GTK_WINDOW(this->win->getWindow()));
}

static void onGtkDemoShown(GObject* proc_object, GAsyncResult* res, gpointer) {
    gboolean success = g_subprocess_wait_finish(G_SUBPROCESS(proc_object), res, NULL);

    if (success) {
        g_message("Gtk demo run successfully!\n");
    } else {
        g_message("Something went wrong running the Gtk demo!\n");
    }
}

void Control::showGtkDemo() {
    std::string binary = "gtk4-demo";
#ifdef __APPLE__
    if (!xoj::util::OwnedCString::assumeOwnership(g_find_program_in_path(binary.c_str()))) {
        // Try absolute path for binary
        auto path = Util::getExePath() / binary;

        binary = Util::toGFilename(path).c_str();
    }
#endif
    auto prog = xoj::util::OwnedCString::assumeOwnership(g_find_program_in_path(binary.c_str()));
    if (!prog) {
        XojMsgBox::showErrorToUser(getGtkWindow(), "gtk4-demo was not found in path");
        return;
    }
    xoj::util::GErrorGuard err{};
    xoj::util::GObjectSPtr<GSubprocess> process(
            g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, xoj::util::out_ptr(err), prog.get(), nullptr), xoj::util::adopt);

    if (err || !process) {
        std::string message = FS(_F("Creating Gtk demo subprocess failed: {1} (exit code: {2})") %
                                 (err ? err->message : "unknown error") % (err ? err->code : -1));
        XojMsgBox::showErrorToUser(getGtkWindow(), message);
        return;
    }

    g_subprocess_wait_async(process.get(), nullptr, reinterpret_cast<GAsyncReadyCallback>(onGtkDemoShown), nullptr);
}

auto Control::loadViewMode(ViewModeId mode) -> bool {
    if (!settings->loadViewMode(mode)) {
        return false;
    }
    if (this->win) {
        this->win->setToolbarVisible(settings->isToolbarVisible());
        this->win->setSidebarVisible(settings->isSidebarVisible());
        setFullscreen(settings->isFullscreen());
    }
    return true;
}

void Control::clipboardCutCopyEnabled(bool enabled) {
    this->actionDB->enableAction(Action::CUT, enabled);
    this->actionDB->enableAction(Action::COPY, enabled);
}

void Control::clipboardPasteEnabled(bool enabled) { this->actionDB->enableAction(Action::PASTE, enabled); }

void Control::clipboardPasteText(string text) {
    auto t = std::make_unique<Text>();
    t->setText(std::move(text));
    t->setFont(settings->getFont());
    t->setColor(toolHandler->getTool(TOOL_TEXT).getColor());
    t->setAlignment(toolHandler->getTool(TOOL_TEXT).getTextAlignment());
    t->setJustify(toolHandler->getTool(TOOL_TEXT).getTextJustify());

    clipboardPaste(std::move(t));
}

void Control::clipboardPasteImage(GdkPixbuf* img) {
    xoj::util::GObjectSPtr<GdkPixbuf> pixbuf(gdk_pixbuf_apply_embedded_orientation(img), xoj::util::adopt);

    gchar* png = nullptr;
    gsize size = 0;
    xoj::util::GErrorGuard error{};
    if (!gdk_pixbuf_save_to_buffer(pixbuf.get(), &png, &size, "png", xoj::util::out_ptr(error), nullptr)) {
        XojMsgBox::showErrorToUser(this->getGtkWindow(), error->message);
        return;
    }
    std::string data(png, size);
    g_free(png);
    clipboardPasteImageData(std::move(data));
}

void Control::clipboardPasteImageData(std::string data) {
    auto image = std::make_unique<Image>();
    image->setImage(std::move(data));
    if (auto error = image->renderBuffer(); error.has_value()) {
        XojMsgBox::showErrorToUser(this->getGtkWindow(), *error);
        return;
    }

    this->pasteImage(std::move(image));
}

void Control::pasteImage(std::unique_ptr<Image> image, double offsetX, double offsetY) {
    auto zoom100 = this->getZoomControl()->getZoom100Value();

    auto [imageWidth, imageHeight] = image->getNaturalSize();
    auto width = imageWidth / zoom100;
    auto height = imageHeight / zoom100;

    auto pageNr = getCurrentPageNo();
    if (pageNr == npos) {
        return;
    }

    this->doc->lock_shared();
    PageRef page = this->doc->getPage(pageNr);
    auto pageWidth = page->getWidth();
    auto pageHeight = page->getHeight();
    page.reset();  // No need to hold a ref to the page anymore
    this->doc->unlock_shared();

    // Size: 3/4 of the page size
    pageWidth = pageWidth * 3.0 / 4.0;
    pageHeight = pageHeight * 3.0 / 4.0;


    double scaling = 1;

    if (width > pageWidth) {
        scaling = pageWidth / width;
    }
    if (height > pageHeight) {
        scaling = std::min(scaling, pageHeight / height);
    }

    scaling /= zoom100;

    image->setTransformation(xoj::util::Matrix::SCALING(scaling, scaling));

    clipboardPaste(std::move(image), offsetX, offsetY);
}

void Control::clipboardPaste(ElementPtr e, double offsetX, double offsetY) {
    double x = 0;
    double y = 0;
    auto pageNr = getCurrentPageNo();
    if (pageNr == npos) {
        return;
    }

    XojPageView* view = win->getXournal()->getViewFor(pageNr);
    if (view == nullptr) {
        return;
    }

    this->doc->lock_shared();
    PageRef page = this->doc->getPage(pageNr);
    Layer* layer = page->getSelectedLayer();
    const double pageWidth = page->getWidth();
    const double pageHeight = page->getHeight();
    this->doc->unlock_shared();

    win->getXournal()->getPasteTarget(x, y);

    const auto& box = e->getBoundingBox();

    x = std::max(0.0, x - box.width / 2);
    y = std::max(0.0, y - box.height / 2);

    if (offsetX != 0.0 || offsetY != 0.0) {
        const double maxX = std::max(0.0, pageWidth - box.width);
        const double maxY = std::max(0.0, pageHeight - box.height);
        x += offsetX;
        y += offsetY;
        if (maxX > 0.0 && x > maxX) {
            x = std::fmod(x, maxX);
        }
        if (maxY > 0.0 && y > maxY) {
            y = std::fmod(y, maxY);
        }
        x = std::clamp(x, 0.0, maxX);
        y = std::clamp(y, 0.0, maxY);
    }

    e->move(x, y);

    Element* const pasted = e.get();
    this->doc->lock();
    layer->addElement(std::move(e));
    this->doc->unlock();
    undoRedo->addUndoAction(std::make_unique<InsertUndoAction>(page, layer, pasted));
    auto sel = SelectionFactory::createFromElementOnLayer(this, page, layer, view, pasted,
                                                          std::numeric_limits<Element::Index>::max());

    win->getXournal()->setSelection(sel.release());
}

void Control::clipboardPasteXournal(ObjectInputStream& in) {
    auto pNr = getCurrentPageNo();
    if (pNr == npos && win != nullptr) {
        return;
    }

    this->doc->lock();
    PageRef page = this->doc->getPage(pNr);
    Layer* layer = page->getSelectedLayer();

    XojPageView* view = win->getXournal()->getViewFor(pNr);

    if (!view || !page) {
        this->doc->unlock();
        return;
    }

    auto selection = std::make_unique<EditSelection>(this, page, page->getSelectedLayer(), view);
    this->doc->unlock();

    try {
        ElementPtr element;
        std::string version = in.readString();
        if (version != PROJECT_STRING) {
            g_warning("Paste from Xournal Version %s to Xournal Version %s", version.c_str(), PROJECT_STRING);
        }

        selection->readSerialized(in);

        int count = in.readInt();
        auto pasteAddUndoAction = std::make_unique<AddUndoAction>(page, layer, false);
        // this will undo a group of elements that are inserted

        std::vector<ElementPtr> owned;  // Until all of it has been read: an error leaves the document as it was
        std::vector<SelectedElement> selected;

        for (int i = 0; i < count; i++) {
            std::string name = in.getNextObjectName();
            element.reset();

            if (name == "Stroke") {
                element = std::make_unique<Stroke>();
            } else if (name == "Image") {
                element = std::make_unique<Image>();
            } else if (name == "TexImage") {
                element = std::make_unique<TexImage>();
            } else if (name == "Text") {
                element = std::make_unique<Text>();
            } else if (name == "Link") {
                element = std::make_unique<Link>();
            } else if (name == "Shape") {
                element = std::make_unique<Shape>();
            } else {
                throw InputStreamException(FS(FORMAT_STR("Get unknown object {1}") % name), __FILE__, __LINE__);
            }

            element->readSerialized(in);
            pasteAddUndoAction->addElement(element.get());
            selected.push_back({element.get(), std::numeric_limits<Element::Index>::max()});
            owned.push_back(std::move(element));
        }
        // The clipboard keeps shape ids and bindings: the paste must not share ids with the copied shapes, and its
        // arrows are bound to the pasted targets, or to nothing. Done once, as the batch is complete.
        xoj::shape::remapIds(owned);
        {
            // An address leads to the same place from anywhere, a page only from its own notebook
            std::shared_lock lock(*this->doc);
            for (auto& e: owned) {
                e->keepLinks([this](const LinkTarget& target) { return target.isWithin(*this->doc); });
            }
        }

        double x = 0;
        double y = 0;
        // calculate x/y of paste target, see clipboardPaste(Element* e)
        win->getXournal()->getPasteTarget(x, y);

        x = std::max(0.0, x - selection->getWidth() / 2);
        y = std::max(0.0, y - selection->getHeight() / 2);

        // calculate difference between current selection position and destination
        auto dx = x - selection->getXOnView();
        auto dy = y - selection->getYOnView();

        // They get their geometry before anybody else can see them
        selection->setElements(selected);
        selection->moveSelection(dx, dy);
        selection->settle();
        {
            std::lock_guard lock(*this->doc);
            for (auto& e: owned) {
                layer->addElement(std::move(e));
            }
        }
        undoRedo->addUndoAction(std::move(pasteAddUndoAction));

        win->getXournal()->setSelection(selection.release());
    } catch (const std::exception& e) {
        g_warning("could not paste, Exception occurred: %s", e.what());
        Stacktrace::printStacktrace();
    }
}

void Control::moveSelectionToLayer(size_t layerNo) {
    PageRef currentP = getCurrentPage();
    if (!currentP || layerNo >= currentP->getLayerCount()) {
        return;
    }
    auto selection = getWindow()->getXournal()->getSelection();
    if (!selection || selection->getSourcePage() != currentP) {
        return;  // The layers are those of the current page
    }

    auto* oldLayer = selection->getSourceLayer();
    auto* newLayer = currentP->getLayers().at(layerNo);
    auto moveSelUndo = std::make_unique<MoveSelectionToLayerUndoAction>(currentP, getLayerController(), oldLayer,
                                                                        currentP->getSelectedLayerId() - 1, layerNo);
    for (const auto& [e, pos]: selection->moveToLayer(newLayer)) {
        moveSelUndo->addElement(newLayer, e, pos);
    }
    undoRedo->addUndoAction(std::move(moveSelUndo));

    getLayerController()->switchToLay(layerNo + 1, /*hideShow=*/false, /*clearSelection=*/false);
}

void Control::deleteSelection() {
    if (win) {
        win->getXournal()->deleteSelection();
    }
}

void Control::clearSelection(bool keepFocus) {
    if (this->win) {
        this->win->getXournal()->clearSelection();
        if (keepFocus) {
            this->win->getPdfToolbox()->cancelSelection();
        } else {
            this->win->getPdfToolbox()->userCancelSelection();
        }
    }
}

void Control::setClipboardHandlerSelection(EditSelection* selection) {
    if (this->clipboardHandler) {
        this->clipboardHandler->setSelection(selection);
    }
    if (statusLine) {
        statusLine->setSelectionActive(selection != nullptr);
    }
    if (this->actionDB) {
        this->actionDB->enableAction(Action::EDIT_LINK, selection != nullptr);
    }
}

void Control::addChangedDocumentListener(DocumentListener* dl) { this->changedDocumentListeners.push_back(dl); }

void Control::removeChangedDocumentListener(DocumentListener* dl) { this->changedDocumentListeners.remove(dl); }

void Control::setCopyCutEnabled(bool enabled) { this->clipboardHandler->setCopyCutEnabled(enabled); }

void Control::setFill(bool fill) {
    EditSelection* sel = nullptr;
    if (this->win) {
        sel = this->win->getXournal()->getSelection();
    }

    if (sel) {
        undoRedo->addUndoAction(UndoActionPtr(
                sel->setFill(fill ? toolHandler->getPenFill() : -1, fill ? toolHandler->getHighlighterFill() : -1,
                             fill ? toolHandler->getTool(TOOL_SHAPE).getFillAlpha() : -1)));
    }
    toolHandler->setFillEnabled(fill);
}

void Control::setLineStyle(const string& style) {
    LineStyle stl = StrokeStyle::parseStyle(style);

    if (this->win && this->win->getXournal()->getSelection()) {
        undoRedo->addUndoAction(this->win->getXournal()->getSelection()->setLineStyle(stl));
    } else if (this->toolHandler->getActiveTool()->getToolType() != TOOL_PEN) {
        this->selectTool(TOOL_PEN);
    }
    this->toolHandler->setLineStyle(stl);
}

void Control::setEraserType(EraserType type) {
    if (type != ERASER_TYPE_NONE) {
        if (this->toolHandler->getActiveTool()->getToolType() != TOOL_ERASER) {
            this->selectTool(TOOL_ERASER);
        }
    }
    this->toolHandler->setEraserType(type);
    this->getCursor()->updateCursor();
}

void Control::setToolSize(ToolSize size) {
    EditSelection* sel = nullptr;
    if (this->win) {
        sel = this->win->getXournal()->getSelection();
    }

    if (sel) {
        undoRedo->addUndoAction(UndoActionPtr(sel->setSize(toolHandler->getToolThickness(TOOL_PEN)[size],
                                                           toolHandler->getToolThickness(TOOL_HIGHLIGHTER)[size],
                                                           toolHandler->getToolThickness(TOOL_ERASER)[size],
                                                           toolHandler->getTool(TOOL_SHAPE).getThickness(size))));
    }
    this->toolHandler->setSize(size);
}

void Control::fontChanged(const XojFont& font) {
    settings->setFont(font);

    if (this->win) {
        if (EditSelection* sel = this->win->getXournal()->getSelection(); sel) {
            undoRedo->addUndoAction(UndoActionPtr(sel->setFont(font)));
        }
    }

    if (TextEditor* editor = getTextEditor(); editor) {
        editor->setFont(font);
    }
    notifyStyleBars();
}

/**
 * GETTER / SETTER
 */

auto Control::getUndoRedoHandler() const -> UndoRedoHandler* { return this->undoRedo; }

auto Control::getZoomControl() const -> ZoomControl* { return this->zoom; }

auto Control::getCursor() const -> XournalppCursor* { return this->cursor; }

auto Control::getDocument() const -> Document* { return this->doc; }

auto Control::getToolHandler() const -> ToolHandler* { return this->toolHandler; }

auto Control::getScheduler() const -> XournalScheduler* { return this->scheduler; }

auto Control::getWindow() const -> MainWindow* { return this->win; }

auto Control::getStyleBarController() const -> xoj::stylebar::StyleBarController* {
    return this->styleBarController.get();
}

void Control::notifyStyleBars() {
    // May fire at startup, before the controller exists
    if (styleBarController) {
        styleBarController->notifyChanged();
    }
}

void Control::syncTextDefaultActions() {
    if (!actionDB || !toolHandler) {
        return;
    }
    const uint32_t attributes = toolHandler->getTextDefaultAttributes();
    actionDB->setActionState(Action::TEXT_BOLD, toolHandler->getTextDefaultBold());
    actionDB->setActionState(Action::TEXT_ITALIC, toolHandler->getTextDefaultItalic());
    actionDB->setActionState(Action::TEXT_UNDERLINE, (attributes & Text::UNDERLINE) != 0);
    actionDB->setActionState(Action::TEXT_STRIKETHROUGH, (attributes & Text::STRIKETHROUGH) != 0);
    actionDB->setActionState(Action::TEXT_SUPERSCRIPT, (attributes & Text::SUPERSCRIPT) != 0);
    actionDB->setActionState(Action::TEXT_SUBSCRIPT, (attributes & Text::SUBSCRIPT) != 0);
}

auto Control::getGtkWindow() const -> GtkWindow* { return this->win ? GTK_WINDOW(this->win->getWindow()) : nullptr; }

void Control::setRotationSnapping(bool enable) {
    settings->setSnapRotation(enable);
    this->actionDB->setActionState(Action::ROTATION_SNAPPING, enable);
}

void Control::setGridSnapping(bool enable) {
    settings->setSnapGrid(enable);
    this->actionDB->setActionState(Action::GRID_SNAPPING, enable);
}

auto Control::getTextEditor() -> TextEditor* {
    if (this->win) {
        return this->win->getXournal()->getTextEditor();
    }
    return nullptr;
}

auto Control::getGladeSearchPath() const -> GladeSearchpath* { return this->gladeSearchPath; }

auto Control::getSettings() const -> Settings* { return settings; }

auto Control::getScrollHandler() const -> ScrollHandler* { return this->scrollHandler; }

auto Control::getSidebar() const -> Sidebar* { return this->sidebar; }

auto Control::getSearchBar() const -> SearchBar* { return this->searchBar; }

auto Control::getAudioController() const -> AudioController* { return this->audioController.get(); }

auto Control::getPageTypes() const -> PageTypeHandler* { return this->pageTypes; }

auto Control::getPageBackgroundChangeController() const -> PageBackgroundChangeController* {
    return this->pageBackgroundChangeController.get();
}

auto Control::getLayerController() const -> LayerController* { return this->layerController; }

auto Control::getPluginController() const -> PluginController* { return this->pluginController; }

auto Control::getPalette() const -> const Palette& { return *(this->palette); }

void Control::applyThemePreset(const ThemePreset& preset, bool applyVariant) {
    ThemePresets::apply(*this->settings, preset, xoj::theme::systemAccentColor(), applyVariant);
    this->settings->deliverChanges();

    if (this->win && applyVariant) {
        // The accent depends on the (possibly just changed) light/dark style
        ThemePresets::applyAccent(*this->settings, preset, xoj::theme::systemAccentColor());
        this->settings->deliverChanges();
    }
}

void Control::refreshCanvasColors() {
    auto preset = ThemePresets::findPreset(this->settings->getThemePresetName());
    if (!preset || !ThemePresets::usesAccent(*preset)) {
        return;
    }
    ThemePresets::applyAccent(*this->settings, *preset, xoj::theme::systemAccentColor());
    this->settings->deliverChanges();
}

auto Control::loadPaletteFromSettings() -> void {
    const auto palettePath = this->settings->getColorPaletteSetting();
    if (palettePath.empty()) {
        if (!this->palette) {
            this->palette = std::make_unique<Palette>(palettePath);
        }
        this->palette->load_default();
        return;
    }

    auto newPalette = std::make_unique<Palette>(palettePath);
    this->palette = std::move(newPalette);

    // If file does not exist there is no need to attempt parsing it
    if (!fs::exists(this->palette->getFilePath())) {
        this->palette->load_default();
        return;
    }

    try {
        this->palette->load();
    } catch (const std::exception& e) {
        this->palette->parseErrorDialog(e);
        this->palette->load_default();
    }
}
