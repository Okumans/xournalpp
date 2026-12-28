#include "Control.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>       // for size_t
#include <cstring>       // for max
#include <exception>     // for exce...
#include <functional>    // for bind
#include <iterator>      // for end
#include <limits>        // for numeric_limits
#include <memory>        // for make...
#include <optional>      // for opti...
#include <regex>         // for regex
#include <shared_mutex>  // for shared_lock
#include <string>        // for string
#include <utility>       // for move
#include <vector>        // for vector

#include "control/AudioController.h"               // for Audi...
#include "control/ClipboardHandler.h"              // for Clip...
#include "control/CompassController.h"             // for Comp...
#include "control/LinkFollower.h"                  // for LinkFollower
#include "control/NavigationHistory.h"             // for Navi...
#include "control/RecentManager.h"                 // for RecentManager
#include "control/ScrollHandler.h"                 // for Scro...
#include "control/SetsquareController.h"           // for Sets...
#include "control/Tool.h"                          // for Tool
#include "control/ToolHandler.h"                   // for Tool...
#include "control/WorkRecovery.h"                  // for WorkRecovery
#include "control/actions/ActionDatabase.h"        // for Acti...
#include "control/canvastool/CanvasTool.h"         // for CanvasTool
#include "control/canvastool/ToolCommands.h"       // for ToolCommands
#include "control/commands/CommandRegistry.h"      // for CommandRegistry
#include "control/commands/PlaceholderRegistry.h"  // for PlaceholderRegistry
#include "control/edit/DocumentEditor.h"           // for DocumentEditor
#include "control/edit/WindowWork.h"               // for WindowWork
#include "control/events/AppEvents.h"              // for AppEvents
#include "control/events/DocumentEventSource.h"    // for DocumentEventSource
#include "control/exportformat/ExportFormat.h"     // for ExportFormat
#include "control/files/Autosave.h"                // for Autosave
#include "control/files/DocumentCloser.h"          // for DocumentCloser
#include "control/files/DocumentOpener.h"          // for DocumentOpener
#include "control/files/DocumentReplacer.h"        // for DocumentReplacer
#include "control/files/DocumentSaver.h"           // for DocumentSaver
#include "control/files/FileDialogs.h"             // for FileDialogs
#include "control/files/GuiLoadBenchmark.h"        // for GuiLoadBenchmark
#include "control/files/MissingPdfQuestion.h"      // for MissingPdfQuestion
#include "control/files/WindowTitle.h"             // for WindowTitle
#include "control/jobs/BaseExportJob.h"            // for Base...
#include "control/jobs/CustomExportJob.h"          // for Cust...
#include "control/jobs/ExportParameters.h"         // for Cust...
#include "control/jobs/PdfExportJob.h"             // for PdfE...
#include "control/jobs/SaveJob.h"                  // for SaveJob
#include "control/jobs/Scheduler.h"                // for JOB_...
#include "control/jobs/XournalScheduler.h"         // for Xour...
#include "control/layer/LayerController.h"         // for Laye...
#include "control/pages/PageController.h"          // for PageController
#include "control/pagetype/PageTypeHandler.h"      // for Page...
#include "control/settings/MetadataManager.h"      // for Meta...
#include "control/settings/Settings.h"
#include "control/settings/ThemePreset.h"
#include "control/settings/ViewModes.h"           // for ViewM..
#include "control/stylebar/StyleBarController.h"  // for StyleBarController
#include "control/stylebar/StyleContext.h"        // for StyleContext
#include "control/tools/EditSelectionContents.h"  // for SelectedElement
#include "control/tools/TextEditor.h"             // for Text...
#include "control/toolstyle/StyleController.h"    // for StyleController
#include "control/toolstyle/StyleDialogs.h"       // for StyleDialogs
#include "control/toolstyle/ToolController.h"     // for ToolController
#include "control/zoom/ZoomControl.h"             // for Zoom...
#include "gui/Layout.h"                           // for Layout
#include "gui/MainWindow.h"                       // for Main...
#include "gui/PageView.h"                         // for XojP...
#include "gui/PdfFloatingToolbox.h"               // for PdfF...
#include "gui/SearchBar.h"                        // for Sear...
#include "gui/StatusLine.h"
#include "gui/ThemeAccent.h"                            // for Sett...
#include "gui/Toast.h"                                  // for showToast
#include "gui/WindowPageNavigation.h"                   // for WindowPageNavigation
#include "gui/WindowPaperQuestions.h"                   // for WindowPaperQuestions
#include "gui/WindowToolUi.h"                           // for WindowToolUi
#include "gui/XournalView.h"                            // for Xour...
#include "gui/XournalppCursor.h"                        // for Xour...
#include "gui/dialog/AboutDialog.h"                     // for Abou...
#include "gui/dialog/ExportDialog.h"                    // for ExportDialog
#include "gui/dialog/GotoDialog.h"                      // for Goto...
#include "gui/dialog/ImportPdfPagesDialog.h"            // for ImportPdfPagesDialog
#include "gui/dialog/PageTemplateDialog.h"              // for Page...
#include "gui/dialog/PageTransformDialog.h"             // for PageTransformDialog
#include "gui/dialog/SelectBackgroundColorDialog.h"     // for Sele...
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
#include "model/Compass.h"                              // for Comp...
#include "model/Document.h"                             // for Docu...
#include "model/DocumentListener.h"                     // for Docu...
#include "model/DocumentWrite.h"                        // for DocumentWrite
#include "model/Element.h"                              // for Element
#include "model/Image.h"                                // for Image
#include "model/Layer.h"                                // for Layer
#include "model/Link.h"                                 // for Link
#include "model/PageTransform.h"                        // for PageChange
#include "model/PageType.h"                             // for Page...
#include "model/Setsquare.h"                            // for Sets...
#include "model/Shape.h"                                // for Shape
#include "model/ShapeBinding.h"                         // for rerouteBindings, LayerBindingTargets
#include "model/ShapeIds.h"                             // for remapIds
#include "model/Stroke.h"                               // for Stroke
#include "model/TexImage.h"                             // for TexI...
#include "model/Text.h"                                 // for Text
#include "model/XojPage.h"                              // for XojPage
#include "plugin/PluginController.h"                    // for Plug...
#include "settings/RecolorParameters.h"                 // for RecolorParameters
#include "undo/EditRecorder.h"                          // for EditRecorder
#include "undo/ElementSteps.h"                          // for insertAsStep
#include "undo/UndoAction.h"                            // for Undo...
#include "util/Assert.h"                                // for xoj_assert
#include "util/Color.h"                                 // for oper...
#include "util/PathUtil.h"                              // for clea...
#include "util/PlaceholderString.h"                     // for Plac...
#include "util/PopupWindowWrapper.h"                    // for PopupWindowWrapper
#include "util/ShippedFonts.h"                          // for fontMap
#include "util/Stacktrace.h"                            // for Stac...
#include "util/Util.h"                                  // for exec...
#include "util/XojMsgBox.h"                             // for XojM...
#include "util/glib_casts.h"                            // for wrap_v
#include "util/i18n.h"                                  // for _, FS
#include "util/raii/CStringWrapper.h"                   // for OwnedCString
#include "util/raii/GLibGuards.h"                       // for GErrorGuard
#include "util/raii/GObjectSPtr.h"                      // for GObjectSPtr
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

Control::Control(GApplication* gtkApp, GladeSearchpath* gladeSearchPath): gtkApp(gtkApp) {
    // Before any widget is made, so that every font list offers the shipped fonts from the start
    xoj::fonts::fontMap();

    this->styleBarController = std::make_unique<xoj::stylebar::StyleBarController>();
    this->events = std::make_unique<xoj::events::AppEvents>(
            xoj::events::AppEvents::Host{[this] { return this->isBlocked(); },
                                         [this](std::function<void()> fn) { this->runWhenUnblocked(std::move(fn)); },
                                         [this] { return this->win && this->win->getXournal()->hasActiveInput(); }});
    this->doc = new Document(this);
    this->doc->setShared();
    this->undoRedo = new UndoRedoHandler(*this->doc, this);
    this->undoRedo->addUndoRedoListener(this);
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

    this->documentEvents = std::make_unique<xoj::events::DocumentEventSource>(*this->events, *this->doc);
    this->documentEvents->registerListener(this);

    // for crashhandling
    setEmergencyDocument(this->doc);


    this->zoom = new ZoomControl();

    this->toolHandler = new ToolHandler(this->settings);
    createToolClasses();
    this->toolHandler->loadState();
    this->toolHandler->loadButtonSettings();

    /**
     * This is needed to update the previews
     */
    this->changeTimout = g_timeout_add_seconds(5, xoj::util::wrap_v<checkChangedDocument>, this);

    this->pageNavigation = std::make_unique<WindowPageNavigation>(*this);
    this->pageController = std::make_unique<PageController>(*this->doc, *this->undoRedo, *this, *this->pageNavigation);
    this->paperQuestions = std::make_unique<WindowPaperQuestions>(*this);
    this->pageBackgroundChangeController = std::make_unique<PageBackgroundChangeController>(
            *this->pageController, *this->doc, *this, *this->settings, *this->pageNavigation, *this->paperQuestions);
    createFileClasses();

    this->layerController = new LayerController(this);
    this->layerController->registerListener(this);

    this->windowWork = std::make_unique<xoj::edit::WindowWork>(*this);
    this->documentEditor = std::make_unique<xoj::edit::DocumentEditor>(*this->doc, *this->undoRedo, *this->windowWork);
    this->commands = std::make_unique<CommandRegistry>([this]() { endGesturesHoldingElements(); });
    this->placeholders = std::make_unique<PlaceholderRegistry>();
    this->toolCommands = std::make_unique<xoj::canvastool::ToolCommands>(
            *this->toolHandler, *this->commands,
            [this](const std::string& id) { this->toolController->selectTool(std::string_view(id)); });
    this->pluginController = new PluginController(this);
    this->pluginController->registerToolbar();
}

void Control::createToolClasses() {
    this->toolUi = std::make_unique<WindowToolUi>(*this);
    this->styleController =
            std::make_unique<StyleController>(*this->toolHandler, *this->settings, *this->undoRedo, *this->toolUi,
                                              [this](ToolType type) { this->toolController->selectTool(type); });
    this->toolController = std::make_unique<ToolController>(*this->toolHandler, *this->settings, *this->events,
                                                            *this->styleController, *this->toolUi);
    this->toolHandler->setListeners(*this->toolController, *this->styleController);
    this->styleBarController->addProviders(
            {*this->toolHandler, *this->settings, *this->styleController, *this->toolController, *this->toolUi});
    this->styleDialogs = std::make_unique<StyleDialogs>(
            StyleDialogs::Host{[this] { return this->win; }, [this] { return this->actionDB.get(); }},
            this->gladeSearchPath, *this->toolHandler, *this->settings, *this->styleController);
}

void Control::createFileClasses() {
    this->dialogs = std::make_unique<GtkFileDialogs>([this] { return getGtkWindow(); }, *this->settings);

    this->guiLoadBenchmark = std::make_unique<GuiLoadBenchmark>(*this->doc, this->gtkApp);

    this->windowTitle = std::make_unique<WindowTitle>(
            *this->doc, *this->undoRedo, *this->settings,
            WindowTitle::Host{[this] { return this->win != nullptr; }, [this] { return getCurrentPageNo(); },
                              [this](const std::string& title, const std::string& headerTitle,
                                     const std::string& headerSubtitle) {
                                  this->win->setDocumentTitle(headerTitle, headerSubtitle);
                                  gtk_window_set_title(getGtkWindow(), title.c_str());
                              }});

    this->autosave = std::make_unique<Autosave>(
            *this->doc, *this->undoRedo, *this->settings, *this->scheduler, *this->dialogs,
            [this] { return this->win && this->win->getXournal()->hasActiveInput(); },
            Util::getStateSubfolder("autosaves"));

    this->documentSaver = std::make_unique<DocumentSaver>(
            *this->doc, *this->undoRedo, *this->settings, *this->autosave, *this->dialogs,
            DocumentSaver::Host{
                    [this] { settleForSaving(); },
                    [this](std::function<void(bool)> callback, std::optional<fs::path> saveAs, uint64_t contentId) {
                        auto* job = new SaveJob(this, std::move(callback), std::move(saveAs), contentId);
                        this->scheduler->addJob(job, JOB_PRIORITY_URGENT);
                        job->unref();
                    },
                    [this] { this->events->note(xoj::events::Event::SAVED); },
                    [](const fs::path& file) { RecentManager::addRecentFileFilename(file); },
                    [this] { this->windowTitle->update(); }});

    this->documentCloser = std::make_unique<DocumentCloser>(
            *this->doc, *this->undoRedo, *this->documentSaver, *this->autosave, *this->dialogs,
            DocumentCloser::Host{[this] { return isBlocked(); }, [this] { clearSelectionEndText(); },
                                 [this] { leaveDocument(); }, [this] { beforeDocumentClear(); },
                                 [this] { afterDocumentClear(); }});

    this->documentReplacer = std::make_unique<DocumentReplacer>(
            *this->doc, *this, *this->settings, *this->zoom, *this->documentCloser,
            DocumentReplacer::Host{[this] { return this->win != nullptr; },
                                   [this](size_t page) { this->scrollHandler->scrollToPage(page); },
                                   [this] { setViewPresentationMode(true); },
                                   [this](const Document& next) { guiLoadBenchmark->documentIsReplaced(next); },
                                   [this] { documentShown(); }});

    this->missingPdfQuestion = std::make_unique<MissingPdfQuestion>(*this->pageBackgroundChangeController, *this->doc,
                                                                    *this->undoRedo, *this, *this->dialogs);

    this->documentOpener = std::make_unique<DocumentOpener>(
            *this->settings, *this->documentCloser, *this->documentReplacer, *this->missingPdfQuestion, *this->dialogs,
            DocumentOpener::Host{[this](bool busy) { getCursor()->setCursorBusy(busy); },
                                 [this](const fs::path& file) { guiLoadBenchmark->start(file); },
                                 [this](const fs::path& file) { workRecovery->offerFor(file); }});

    this->workRecovery = std::make_unique<WorkRecovery>(
            *this->documentCloser, *this->documentOpener, *this->autosave, *this->dialogs,
            [this] { return this->win != nullptr; }, Util::getStateSubfolder("autosaves"));
}

Control::~Control() {
    aliveFlag.invalidate();
    this->toolHandler->close();  // The plugins' tools go away below; the window is gone or going
    this->events->close();
    this->styleDialogs.reset();  // Closes them: they must not answer any more
    this->styleController->cancelRecolor();
    cancelPrintSession();
    detachStatusLine();
    g_source_remove(this->changeTimout);
    this->autosave->enableAutosave(false);

    // Waits for the running jobs: an autosave among them would write its file again after it was deleted
    this->scheduler->stop();
    this->autosave->deleteLastAutosaveFile();
    // Before the services they use
    this->workRecovery.reset();
    this->documentOpener.reset();
    this->missingPdfQuestion.reset();
    this->documentReplacer.reset();
    this->documentCloser.reset();
    this->documentSaver.reset();
    this->autosave.reset();
    this->changedPages.clear();  // can be removed, will be done by implicit destructor

    this->toolCommands.reset();
    delete this->pluginController;
    this->pluginController = nullptr;
    delete this->clipboardHandler;
    this->clipboardHandler = nullptr;
    this->documentEditor.reset();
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

    toolController->selectTool(std::string_view(toolHandler->activeCanvasTool().id()));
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

    styleController->toolLineStyleChanged();

    this->clipboardHandler = new ClipboardHandler(this, win->getXournal()->getWidget());
    this->statusLine = std::make_unique<StatusLine>(*this, *win);

    this->autosave->enableAutosave(settings->isAutosaveEnabled());
    // The plugins are loaded: a tool which is added from now on is not the one of the last time
    this->toolHandler->stopAwaitingTool();
}

void Control::detachStatusLine() { this->statusLine.reset(); }

void Control::detachWindow() {
    this->styleDialogs->cancel();
    this->styleController->cancelRecolor();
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

void Control::updatePageNumbers(size_t page, size_t pdfPage) {
    if (this->win == nullptr) {
        return;
    }

    this->win->updatePageNumbers(page, this->doc->getPageCount(), pdfPage);
    this->sidebar->selectPageNr(page, pdfPage);

    this->metadata->storeMetadata(this->doc->getEvMetadataFilename(), static_cast<int>(page),
                                  getZoomControl()->getZoomReal());
    if (settings->isPageNumberInTitlebarShown()) {
        this->windowTitle->update();
    }

    pageController->updatePageActions();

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
    }
    if (EditSelection* sel = win ? win->getXournal()->getSelection() : nullptr) {
        // During a drag, the arrows bound to the elements are drawn as they would be after it
        sel->cancelDrag();
    }
}

void Control::settleForSaving() {
    settleForOutput();
    if (win) {
        win->getXournal()->endTextAllPages();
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
                                             styleBarController->notifyChanged();
                                         }
                                     }});
    }
}

void Control::editLinkOfWords(const TextEditor& editor) {
    const auto words = editor.getWordsToLink();
    if (!words) {
        xoj::gui::showToast(win->getToastOverlay(), _("Select the words to link first"), 3);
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

void Control::insertPdfPages() {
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
                    if (const auto error =
                                this->pageController->insertPdfPages(selection.pdfPath, selection.pages, position);
                        !error.empty()) {
                        XojMsgBox::showErrorToUser(this->getGtkWindow(), error);
                    }
                }));
        popup.show(getGtkWindow());
    }));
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
                                   const size_t position = response == Responses::AFTER ?
                                                                   ctrl->getCurrentPageNo() + 1 :
                                                                   ctrl->getDocument()->getPageCount();
                                   ctrl->getPageController().insertPageOfPdf(pdfPage, position);
                               }
                           }));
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
    settleForSaving();  // The preview shows what is on the pages

    auto popup = xoj::popup::PopupWindowWrapper<xoj::popup::PageTransformDialog>(
            this->gladeSearchPath, this->settings, this->doc, current, pageController->selectedPages(),
            aliveFlag.bind([this](const std::vector<size_t>& pages, const xoj::PageChange& change) {
                pageController->transformPages(pages, change);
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

    PageType bg = p->getBackgroundType();
    if (bg.isSpecial()) {
        return;
    }

    xoj::popup::PopupWindowWrapper<SelectBackgroundColorDialog> dlg(this, aliveFlag.bind([p, ctrl = this](Color color) {
        // The page may have moved, or be gone, since the dialog was opened
        ctrl->pageController->setBackgroundColor(p, color);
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
        windowTitle->update();
    }
    styleBarController->notifyChanged();
}

void Control::undoRedoPageChanged(PageRef page) {
    if (std::find(begin(this->changedPages), end(this->changedPages), page) == end(this->changedPages)) {
        this->changedPages.emplace_back(std::move(page));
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
        autosave->enableAutosave(settings->isAutosaveEnabled());
    }
    if (intersects(changed, SettingsGroup::WindowTitle)) {
        windowTitle->update();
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

void Control::print() { showPrintDialog({}); }

void Control::printSelectedPages() { showPrintDialog(pageController->selectedPages()); }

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

    this->documentCloser->runWaitingCloses();
    // After the closes, which were asked for first
    for (auto& fn: std::exchange(this->waitingForUnblock, {})) {
        aliveFlag.post(std::move(fn));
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

void Control::setUncommittedChange(bool uncommitted) {
    const bool wasChanged = this->undoRedo->isChanged();
    this->undoRedo->setUncommittedChange(uncommitted);
    if (this->undoRedo->isChanged() != wasChanged) {
        windowTitle->update();
    }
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

void Control::exportSelectedPages() { showExportDialog(pageController->selectedPages()); }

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
            this->pluginController->stopBackgroundWork();
            this->scheduler->lock();
            this->scheduler->removeAllJobs();
            this->scheduler->unlock();
            this->scheduler->stop();  // Finish current task. Must be called to finish pending saves.
            // Must be done after all jobs has finished (Segfault on save/export)
            this->documentCloser->closeDocument();
            settings->save();
            if (gtkApp) {
                g_application_quit(G_APPLICATION(gtkApp));
            }
        }
    };

    this->documentCloser->close(std::move(afterClosed), true, allowCancel);
}

void Control::leaveDocument() {
    doc->lock_shared();
    auto const& file = doc->getEvMetadataFilename();
    doc->unlock_shared();
    metadata->storeMetadata(file, static_cast<int>(getCurrentPageNo()), zoom->getZoomReal());
    metadata->documentChanged();

    resetGeometryTool();
}

void Control::beforeDocumentClear() {
    // A recolouring of formulas in this document must not commit into the next one
    this->styleController->cancelRecolor();

    cancelPrintSession();
}

void Control::afterDocumentClear() {
    if (navHistory) {
        navHistory->reset();
    }

    this->undoRedoChanged();
}

void Control::documentShown() {
    windowTitle->update();
    win->getXournal()->forceUpdatePagenumbers();
    getCursor()->updateCursor();
    pageController->updatePageActions();
    win->focusCanvasAfterLoad();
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

    Element* const pasted = xoj::undo::insertAsStep(*this, page, *layer, std::move(e));
    auto sel = SelectionFactory::createFromElementOnLayer(this, page, layer, view, pasted,
                                                          std::numeric_limits<Element::Index>::max());

    win->getXournal()->setSelection(sel.release());
}

void Control::clipboardPasteXournal(ObjectInputStream& in) {
    auto pNr = getCurrentPageNo();
    if (pNr == npos && win != nullptr) {
        return;
    }

    PageRef page;
    {
        std::shared_lock lock(*this->doc);
        page = this->doc->getPage(pNr);
    }
    XojPageView* view = win->getXournal()->getViewFor(pNr);
    if (!view || !page) {
        return;
    }
    Layer* layer = page->getSelectedLayer();
    auto selection = std::make_unique<EditSelection>(this, page, layer, view);

    try {
        ElementPtr element;
        std::string version = in.readString();
        if (version != PROJECT_STRING) {
            g_warning("Paste from Xournal Version %s to Xournal Version %s", version.c_str(), PROJECT_STRING);
        }

        selection->readSerialized(in);

        int count = in.readInt();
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
        const auto selectedElements = selection->getElementsView().clone();
        selection->moveSelection(dx, dy);
        selection->settle();
        EditRecorder edit(*this->doc);
        InsertionOrder onTop;
        onTop.reserve(owned.size());
        for (auto& e: owned) {
            onTop.emplace_back(std::move(e));
        }
        edit.insert(page, *layer, std::move(onTop));
        undoRedo->addUndoAction(edit.finish(xoj::undo::pasteText({selectedElements.begin(), selectedElements.end()})));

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

    Layer* const target = currentP->getLayers().at(layerNo);
    if (target == selection->getSourceLayer()) {
        return;
    }
    EditRecorder edit(*this->doc);
    selection->moveToLayer(edit, target);
    edit.useLayer(currentP, layerNo + 1);
    undoRedo->addUndoAction(edit.finish(_("Move selection to layer")));
    currentP->fireLayerInUseChanged();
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
