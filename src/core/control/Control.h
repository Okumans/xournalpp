/*
 * Xournal++
 *
 * The main Control
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <list>        // for list
#include <memory>      // for unique_ptr
#include <optional>    // for optional
#include <string>      // for string, allocator
#include <vector>      // for vector

#include <adwaita.h>  // for AdwToastOverlay
#include <gio/gio.h>  // for GApplication
#include <glib.h>     // for guint
#include <gtk/gtk.h>  // for GtkLabel

#include "audio/AudioSystem.h"                      // for AudioSystem
#include "control/OutputSource.h"                   // for OutputSource
#include "control/exportformat/ExportRunner.h"      // for ExportRunner
#include "control/jobs/ProgressListener.h"          // for ProgressListener
#include "control/settings/SettingsListeners.h"     // for SettingsGroup
#include "control/settings/ViewModes.h"             // for ViewModeId
#include "control/tools/EditSelection.h"            // for OrderChange
#include "enums/Action.enum.h"                      // for Action
#include "gui/toolbarMenubar/model/ColorPalette.h"  // for ColorPalette
#include "model/DocumentHandler.h"                  // for DocumentHandler
#include "model/DocumentListener.h"                 // for DocumentListener
#include "model/GeometryTool.h"                     // for GeometryTool
#include "model/PageRef.h"                          // for PageRef
#include "undo/UndoRedoHandler.h"                   // for UndoRedoHandler (ptr only)
#include "util/Registration.h"
#include "util/raii/AliveFlag.h"

struct ThemePreset;
class GeometryToolController;
class AudioController;
class FileDialogs;
class FullscreenHandler;
class GuiLoadBenchmark;
class Sidebar;
class SidebarTabs;
class XojPageView;
class GladeSearchpath;
class MetadataManager;
class MissingPdfQuestion;
class WorkBar;
class XournalppCursor;
class PageBackgroundChangeController;
class PageController;
class PageNavigation;
class PaperQuestions;
class PageTypeHandler;
class LayerController;
class PlaceholderRegistry;
class CommandRegistry;
namespace xoj::canvastool {
class ToolCommands;
}
class PluginController;
class Document;
class DocumentCloser;
class DocumentOpener;
class DocumentReplacer;
class DocumentSaver;
class EditSelection;
class Element;
class Image;
class MainWindow;
class ScrollHandler;
class SearchBar;
class Settings;
namespace xoj::edit {
class DocumentEditor;
class WindowWork;
}  // namespace xoj::edit
namespace xoj::events {
class AppEvents;
class DocumentEventSource;
}  // namespace xoj::events
struct ThemePreset;
class StatusLine;
class TextEditor;
class XournalScheduler;
class ZoomControl;
class StyleController;
class StyleDialogs;
class ToolController;
class ToolHandler;
class ToolMenuHandler;
class ToolUi;
class ClipboardController;
namespace xoj::align {
class AlignController;
}
class ClipboardUi;
class WindowTitle;
class WorkRecovery;
class XojPdfRectangle;
class ActionDatabase;
class Autosave;
class NavigationHistory;

namespace xoj::importing {
class ImportFormatRegistry;
}
namespace xoj::stylebar {
class StyleBarController;
}  // namespace xoj::stylebar

namespace PrintHandler {
class PrintSession;
}

class Control:
        public DocumentHandler,
        public UndoRedoListener,
        public ProgressListener {
public:
    Control(GApplication* gtkApp, GladeSearchpath* gladeSearchPath);
    Control(Control const&) = delete;
    Control(Control&&) = delete;
    auto operator=(Control const&) -> Control& = delete;
    auto operator=(Control&&) -> Control& = delete;
    ~Control() override;

    void initWindow(MainWindow* win, bool disableAudio);
    void detachWindow();
    void detachStatusLine();
    void setStatusTextEditing(bool editing);

    [[nodiscard]] xoj::util::AliveToken getAliveToken() const noexcept { return aliveFlag.token(); }
    void cancelPrintSession();
    [[nodiscard]] bool hasActivePrintSession() const;

public:
    void print();
    void printSelectedPages();
    /// The print dialog, as last used or with some of the pages selected
    void showPrintDialog(const std::vector<size_t>& preselectedPages);
    void exportAsPdf();
    void exportAs();
    void quit(bool allowCancel = true);

    /// Tells the user if the settings file could not be read, and where the copy of it is. Call once, after start.
    void reportUnreadableSettings();

    // Menu edit
    void showSettings();
    /// The settings of this plugin, over the window `parent`. What was refused is told in `overlay`
    void showPluginSettings(const std::string& plugin, GtkWindow* parent, AdwToastOverlay* overlay);

private:
    void onSettingsChanged(SettingsGroup changed);
    /// What can be done with the selection, or whether there is one, may have changed
    void updateSelectionCommands();

public:
    // Menu Help
    void showAbout();
    void showGtkDemo();

    void updatePageNumbers(size_t page, size_t pdfPage);

    /**
     * Save current state (selected tool etc.)
     */
    void saveSettings();

    /// UndoRedoHandler::setUncommittedChange(), and the title shows it
    void setUncommittedChange(bool uncommitted);
    void setViewPairedPages(bool enabled);
    void setViewFullscreenMode(bool enabled);
    void setViewPresentationMode(bool enabled);
    void setPairsOffset(int numOffset);
    void setViewColumns(int numColumns);
    void setViewRows(int numRows);
    void setViewLayoutVert(bool vert);
    void setViewLayoutR2L(bool r2l);
    void setViewLayoutB2T(bool b2t);

    void setFullscreen(bool enabled);
    void setShowSidebar(bool enabled);
    void setShowToolbar(bool enabled);

    void gotoPage();

    void paperTemplate();
    /// Of every page whose paper has this pattern
    void repaintPagesWithPattern(std::string_view id);
    void paperFormat();
    void changePageBackgroundColor();

    /**
     * Loads the view mode (hide/show menu-,tool-&sidebar)
     */
    bool loadViewMode(ViewModeId mode);

    /**
     * @brief Search text on the given page. The matches (if any) are stored in the XojPageView::SearchControl instance.
     * @param occurrences If not nullptr, the pointed variable will contain the number of matches on the page
     * @param matchRect If not nullptr, will contain the topleft point of the first match on the page
     *                          (Used for scrolling to the first match)
     * @return true if at least one match was found
     */
    bool searchTextOnPage(const std::string& text, size_t pageNumber, size_t index, size_t* occurrences,
                          XojPdfRectangle* matchRect);

    /**
     * Fire page selected, but first check if the page Number is valid
     *
     * @return the page ID or size_t_npos if the page is not found
     */
    size_t firePageSelected(const PageRef& page);
    void firePageSelected(size_t page);
    /// Scrolling made this the page seen most. Unlike firePageSelected(), leaves alone a number that is current
    /// already.
    void pageScrolledTo(size_t page);

    /// Asks for a PDF file and its pages, and where to insert them
    void insertPdfPages();
    /// Removes the set square or compass if it lies on this view, which is about to be destroyed
    void onPageViewRemoved(const XojPageView* view);
    void exportSelectedPages();
    /// The export dialog, for all pages or with some of them selected
    void showExportDialog(std::optional<std::vector<size_t>> preselectedPages);

    /**
     * Ask the user whether a page with the given id
     * should be added to the document.
     */
    void askInsertPdfPage(size_t pdfPage);


    /**
     * Get the navigation history handler.
     */
    NavigationHistory* getNavigationHistory() const;

    // selection handling
    /**
     * Clears the selection (and the PDF text selection). The keyboard goes back to the canvas, as when the user
     * cancels the selection, unless keepFocus: for a change made by code while the user works in a toolbar widget,
     * e.g. the style row rebuilding the selection after an edit.
     */
    void clearSelection(bool keepFocus = false);

    void moveSelectionToLayer(size_t layerNo);

    void setCopyCutEnabled(bool enabled);

    /// Like clearSelection(keepFocus), and ends the text editing
    void clearSelectionEndText(bool keepFocus = false);

    /**
     * Gives the document what is held outside of it, for something that only looks at it: a running gesture ends and
     * the text being typed is written back. The selection and the editor stay.
     */
    void settleForOutput();
    /// The same, and ends the text editing
    void settleForSaving();
    /// settleForOutput(), and hands the document to a print or an export
    [[nodiscard]] OutputSource handToOutput();
    /// XournalView::endGesturesHoldingElements()
    void endGesturesHoldingElements();
    /// Whether a job holds the application: see block(). An export does not, see ExportRunner::isRunning()
    bool isBlocked() const { return !blockers.empty(); }
    /// Runs `fn` from the main loop when the last job lets go of the application. Only while isBlocked()
    void runWhenUnblocked(std::function<void()> fn) { waitingForUnblock.push_back(std::move(fn)); }

    /// Runs `fn` now, or once the main window is shown: a dialog which opens before would be behind it
    void runWhenWindowIsShown(std::function<void()> fn);
    /// The main window was shown
    void windowShown();

    void selectAllOnPage();

    void reorderSelection(EditSelection::OrderChange change);

    /// Opens the editor for the link of the words of the text that is edited, or of the selected elements
    void editLink();

    TextEditor* getTextEditor();

    GladeSearchpath* getGladeSearchPath() const;

    void disableSidebarTmp(bool disabled);

    XournalScheduler* getScheduler() const;

    /// The user can do nothing until unblock(): for short work which needs the document as it is
    void block(const std::string& name);
    void unblock(const std::string& name);
    void setClipboardHandlerSelection(EditSelection* selection);

    void addChangedDocumentListener(DocumentListener* dl);
    void removeChangedDocumentListener(DocumentListener* dl);

    Settings* getSettings() const;
    ToolHandler* getToolHandler() const;
    ToolController& getToolController() const { return *toolController; }
    StyleController& getStyleController() const { return *styleController; }
    StyleDialogs& getStyleDialogs() const { return *styleDialogs; }
    ZoomControl* getZoomControl() const;
    Document* getDocument() const;
    UndoRedoHandler* getUndoRedoHandler() const;
    MainWindow* getWindow() const;
    /// The contextual style bar (text editor, selection or tool)
    xoj::stylebar::StyleBarController* getStyleBarController() const;

    GtkWindow* getGtkWindow() const;
    ScrollHandler* getScrollHandler() const;
    /// nullptr without a window
    StatusLine* getStatusLine() const { return statusLine.get(); }
    PageRef getCurrentPage();
    size_t getCurrentPageNo() const;
    XournalppCursor* getCursor() const;
    Sidebar* getSidebar() const;
    SearchBar* getSearchBar() const;
    AudioController* getAudioController() const;
    PageTypeHandler* getPageTypes() const;
    PageBackgroundChangeController* getPageBackgroundChangeController() const;
    LayerController* getLayerController() const;
    PageController& getPageController() const { return *pageController; }
    PluginController* getPluginController() const;
    const Palette& getPalette() const;

    bool copy();
    bool cut();
    bool paste();

    void help();


public:
    // UndoRedoListener interface
    void undoRedoChanged() override;
    void undoRedoPageChanged(PageRef page) override;

public:
    // ProgressListener interface
    void setMaximumState(size_t max) override;
    void setCurrentState(size_t state) override;

public:
    void deleteSelection();
    /// Cut, copy and paste, and what is put on the page from outside (a drop)
    ClipboardController& getClipboardController() const { return *clipboard; }

public:
    Autosave& getAutosave() const { return *autosave; }
    DocumentSaver& getDocumentSaver() const { return *documentSaver; }
    DocumentCloser& getDocumentCloser() const { return *documentCloser; }
    /// The export formats, and the export which is being written
    xoj::exporting::ExportRunner& getExports() const { return *exports; }
    /// What shows the work which is going on. nullptr without a window
    WorkBar* getWorkBar() const { return workBar.get(); }
    DocumentOpener& getDocumentOpener() const { return *documentOpener; }
    /// What can be opened
    xoj::importing::ImportFormatRegistry& getImportFormats() const { return *importFormats; }
    WorkRecovery& getWorkRecovery() const { return *workRecovery; }
    GuiLoadBenchmark& getGuiLoadBenchmark() const { return *guiLoadBenchmark; }
    WindowTitle& getWindowTitle() const { return *windowTitle; }
    /// The commands which are added while the program runs, for example by plugins
    CommandRegistry& getCommands() const { return *commands; }
    /// The tabs of the sidebar. Plugins are loaded before there is a window
    SidebarTabs& getSidebarTabs() const { return *sidebarTabs; }
    /// For everything which changes the document at once. A gesture uses an EditRecorder
    xoj::edit::DocumentEditor& getDocumentEditor() const { return *documentEditor; }
    xoj::events::AppEvents& getEvents() const { return *events; }
    xoj::align::AlignController& getAlignController() const { return *alignController; }
    /// The texts which are added while the program runs and which a toolbar can show
    PlaceholderRegistry& getPlaceholders() const { return *placeholders; }
    inline ActionDatabase* getActionDatabase() const { return actionDB.get(); }
    void loadPaletteFromSettings();
    /// Apply a theme preset to the settings and refresh whatever shows it (canvas, palette, color scheme)
    void applyThemePreset(const ThemePreset& preset, bool applyVariant);
    /// The system accent color changed: re-resolve the colors of the applied theme preset that follow it
    void refreshCanvasColors();

protected:
    void setRotationSnapping(bool enable);
    void setGridSnapping(bool enable);

    static bool checkChangedDocument(Control* control);


private:
    void editLinkOfWords(const TextEditor& editor);

    /**
     * @brief Creates the specified geometric tool if it's not on the current page yet. Deletes it if it already exists.
     * @return true if a geometric tool was created
     */
    template <class ToolClass, class ViewClass, class ControllerClass, class InputHandlerClass,
              GeometryToolType toolType>
    bool toggleGeometryTool();
    void resetGeometryTool();

    /**
     * @brief Creates a compass if it's not on the current page yet. Deletes it if it already exists.
     * @return true if a compass was created
     */
    bool toggleCompass();
    /**
     * @brief Creates a setsquare if it's not on the current page yet. Deletes it if it already exists.
     * @return true if a setsquare was created
     */
    bool toggleSetsquare();

    /// A gesture is under way on a page, or a modal dialog is open
    bool isUserBusy() const;
    // What DocumentCloser and DocumentReplacer tell
    void leaveDocument();
    void beforeDocumentClear();
    void afterDocumentClear();
    void documentShown();

    // Created first: the listeners of the tool handler may fire while the other members are built
    std::unique_ptr<xoj::stylebar::StyleBarController> styleBarController;

    UndoRedoHandler* undoRedo = nullptr;
    /// Made first, so that everything can note its changes from the start
    std::unique_ptr<xoj::events::AppEvents> events;
    std::unique_ptr<xoj::events::DocumentEventSource> documentEvents;
    /// Of the undo history, in the order in which they run
    xoj::util::Registration editNotes;
    ZoomControl* zoom = nullptr;

    Settings* settings = nullptr;
    std::unique_ptr<Palette> palette;
    MainWindow* win = nullptr;

    Document* doc = nullptr;

    Sidebar* sidebar = nullptr;
    SearchBar* searchBar = nullptr;
    std::unique_ptr<StatusLine> statusLine;

    ToolHandler* toolHandler;

    ScrollHandler* scrollHandler;


    GApplication* gtkApp = nullptr;

    /**
     * The cursor handler
     */
    XournalppCursor* cursor;

    /**
     * Timeout id: the timeout watches the changes and actualizes the previews from time to time
     */
    guint changeTimout;

    /**
     * The pages wihch has changed since the last update (for preview update)
     */
    std::vector<PageRef> changedPages;

    /**
     * DocumentListener instances that are to be updated by checkChangedDocument.
     */
    std::list<DocumentListener*> changedDocumentListeners;

    xoj::util::Registration settingsSubscription;
    /// Pages whose paper pattern came or went are drawn anew
    xoj::util::Registration patternSubscription;


    XournalScheduler* scheduler;

    /**
     * State / Blocking attributes
     */
    std::unique_ptr<WorkBar> workBar;  ///< While there is a window
    size_t maxState = 0;
    /// The names of the blocking jobs queued or running: the window stays blocked until the last one is done
    std::vector<std::string> blockers;
    std::vector<std::function<void()>> waitingForUnblock;  ///< See runWhenUnblocked()
    std::vector<std::function<void()>> waitingForWindow;   ///< See runWhenWindowIsShown()
    bool isWindowShown = false;

    GladeSearchpath* gladeSearchPath;

    MetadataManager* metadata;

    PageTypeHandler* pageTypes;


    LayerController* layerController;

    std::unique_ptr<PageNavigation> pageNavigation;
    std::unique_ptr<PageController> pageController;
    std::unique_ptr<PaperQuestions> paperQuestions;
    std::unique_ptr<PageBackgroundChangeController> pageBackgroundChangeController;

    std::unique_ptr<GeometryTool> geometryTool;
    std::unique_ptr<GeometryToolController> geometryToolController;

    std::unique_ptr<NavigationHistory> navHistory;

    /// Makes the classes for the tools and the style, which hear the tool handler from then on
    void createToolClasses();
    std::unique_ptr<ToolUi> toolUi;
    std::unique_ptr<ClipboardUi> clipboardUi;
    std::unique_ptr<ClipboardController> clipboard;
    std::unique_ptr<xoj::align::AlignController> alignController;
    std::unique_ptr<StyleController> styleController;
    std::unique_ptr<ToolController> toolController;
    std::unique_ptr<StyleDialogs> styleDialogs;

    /// Makes the classes for the document's file and connects them. Each uses only those above it.
    void createFileClasses();
    std::unique_ptr<FileDialogs> dialogs;
    std::unique_ptr<GuiLoadBenchmark> guiLoadBenchmark;
    std::unique_ptr<WindowTitle> windowTitle;
    std::unique_ptr<Autosave> autosave;
    std::unique_ptr<DocumentSaver> documentSaver;
    std::unique_ptr<DocumentCloser> documentCloser;
    std::unique_ptr<xoj::exporting::ExportRunner> exports;
    std::unique_ptr<DocumentReplacer> documentReplacer;
    std::unique_ptr<MissingPdfQuestion> missingPdfQuestion;
    std::unique_ptr<xoj::importing::ImportFormatRegistry> importFormats;
    std::unique_ptr<DocumentOpener> documentOpener;
    std::unique_ptr<WorkRecovery> workRecovery;

    std::unique_ptr<xoj::edit::WindowWork> windowWork;
    std::unique_ptr<xoj::edit::DocumentEditor> documentEditor;
    std::unique_ptr<CommandRegistry> commands;
    /// After the commands: it adds to them
    std::unique_ptr<xoj::canvastool::ToolCommands> toolCommands;
    std::unique_ptr<PlaceholderRegistry> placeholders;
    std::unique_ptr<SidebarTabs> sidebarTabs;
    /// While there is a window
    std::vector<xoj::util::Registration> builtInTabs;

    /**
     * Manage all Xournal++ plugins
     */
    PluginController* pluginController;

    std::unique_ptr<ActionDatabase> actionDB;
    template <Action a>
    friend struct ActionProperties;

    // Keep after the ActionDatabase so it is destroyed first: ~AudioController refers to the ActionDatabase
    std::unique_ptr<AudioController> audioController;
    /// Audio turned out not to work after the window was made: takes the controller and its buttons away
    void removeAudio(const std::string& error);
    xoj::audio::AudioSystem::Initializer audioSystemInitializer;

public:
    /// What initializes the audio system instead of PortAudio; before initWindow(). For tests
    void setAudioSystemInitializer(xoj::audio::AudioSystem::Initializer init) {
        this->audioSystemInitializer = std::move(init);
    }

private:
    std::unique_ptr<PrintHandler::PrintSession> printSession;
    xoj::util::AliveFlag aliveFlag;
};
