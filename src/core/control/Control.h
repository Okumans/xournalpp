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

#include <cstddef>      // for size_t
#include <functional>   // for function
#include <memory>       // for unique_ptr
#include <mutex>        // for mutex
#include <optional>     // for optional
#include <string>       // for string, allocator
#include <string_view>  // for string_view
#include <vector>       // for vector

#include <gdk-pixbuf/gdk-pixbuf.h>  // for GdkPixbuf
#include <gio/gio.h>                // for GApplication
#include <glib.h>                   // for guint
#include <gtk/gtk.h>                // for GtkLabel

#include "control/AutosaveRecord.h"                 // for AutosaveRecord
#include "control/OutputSource.h"                   // for OutputSource
#include "control/PostponedWhileBusy.h"             // for PostponedWhileBusy
#include "control/ShapeToolKind.h"                  // for ShapeToolKind
#include "control/ToolEnums.h"                      // for ToolSize, ToolType
#include "control/WorkRecovery.h"                   // for WorkRecovery, RestoredWork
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
#include "util/raii/GObjectSPtr.h"

#include "ClipboardHandler.h"  // for ClipboardListener
#include "ToolHandler.h"       // for ToolListener
#include "filesystem.h"        // for path

struct ThemePreset;
class LoadHandler;
class GeometryToolController;
class AudioController;
class FileDialogs;
class FullscreenHandler;
class Sidebar;
class XojPageView;
class GladeSearchpath;
class MetadataManager;
class XournalppCursor;
class MetadataEntry;
class PageBackgroundChangeController;
class PageTemplateSettings;
class PageTypeHandler;
class BaseExportJob;
class LayerController;
class PlaceholderRegistry;
class CommandRegistry;
class PluginController;
class Document;
class EditSelection;
class Element;
class Image;
class MainWindow;
class ObjectInputStream;
class ScrollHandler;
class SearchBar;
class Settings;
namespace xoj::events {
class AppEvents;
class DocumentEventSource;
}  // namespace xoj::events
struct ThemePreset;
class StatusLine;
class TextEditor;
class XournalScheduler;
class ZoomControl;
class ToolMenuHandler;
class WindowTitle;
class XojFont;
class XojPdfRectangle;
class ActionDatabase;
class NavigationHistory;

namespace xoj {
struct PageChange;
}  // namespace xoj

namespace xoj::stylebar {
class StyleBarController;
}  // namespace xoj::stylebar

namespace PrintHandler {
class PrintSession;
}

class Control:
        public ToolListener,
        public DocumentHandler,
        public UndoRedoListener,
        public ClipboardListener,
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
    /**
     * Opens what a crashed or killed program left behind, as an unsaved document. Asks before the open document is
     * closed; if the user keeps that one, `callback` is not called.
     * @param callback Gets nullptr, or the work if it could not be loaded: the open document stays then
     */
    void restoreWork(RestoredWork work, std::function<void(RestoredWork* failed)> callback);
    /// The document that is open now was read from `work`: it is unsaved, and `work` stays until it is saved
    void finishRestore(RestoredWork work);
    WorkRecovery& getWorkRecovery() const { return *workRecovery; }
    void cancelPrintSession();
    [[nodiscard]] bool hasActivePrintSession() const;

public:
    /// Asymchronously closes the current document and replaces it by a new file
    void newFile();

    /// @brief Shows an open file dialog and opens the selected file after closing the previously opened file
    void askToOpenFile();
    /**
     * @brief Asynchronously opens the provided path, safely closes the current opened document and replaces it with the
     * newly parsed file. Calls callback afterwards, with boolean parameter true on success. Does nothing to this->doc
     * in case of failure at any point.
     */
    void openFile(
            fs::path filepath, std::function<void(bool)> callback = [](bool) {}, int scrollToPage = -1,
            bool forceOpen = false);
    /// Shows an open file dialog and opens the selected file
    void askToAnnotatePdf();

    /**
     * (Potentially asynchronously) Opens the given file without saving any previously opened Document. Calls callback
     * afterwards, with boolean parameter true if success. If it fails, the open document stays. WARNING: may lead to
     * data loss if the current Document has not been saved yet.
     */
    void openFileWithoutSavingTheCurrentDocument(fs::path filepath, bool attachToDocument, int scrollToPage,
                                                 std::function<void(bool)> callback);

    /** Report the first fully rendered page for the opt-in GUI load benchmark. */
    void reportFirstPageRendered();

    void print();
    void printSelectedPages();
    /// The print dialog, as last used or with some of the pages selected
    void showPrintDialog(const std::vector<size_t>& preselectedPages);
    void exportAsPdf();
    void exportAs();
    void quit(bool allowCancel = true);

    /**
     * @brief Asynchronously saves the document and calls callback afterwards with boolean parameter true on success.
     * May ask the user for a place to save if necessary.
     */
    void save(std::function<void(bool)> callback = [](bool) {});
    /**
     * @brief Asks the user for a new location, asynchronously saves the document there and calls callback afterwards.
     */
    void saveAs(std::function<void(bool)> callback = [](bool) {});

    /// The document was written to its file, as it was in `savedState`
    void resetSavedStatus(UndoRedoHandler::StateId savedState);
    /// Whether to tell the user that autosaving `state` failed: once per state, as autosave keeps trying
    bool shouldReportAutosaveFailure(UndoRedoHandler::StateId state);
    /// Tells the user if the settings file could not be read, and where the copy of it is. Call once, after start.
    void reportUnreadableSettings();

    /**
     * Close the current document, prompting to save unsaved changes.
     *
     * @param callback Called after trying to close the document, with param true in case of success, false otherwise.
     * @param allowDestroy Whether clicking "Discard" should destroy the current document.
     * @param allowCancel Whether the user should be able to cancel closing the document.
     * @param forceClose Whether to skip the save dialog and unconditionally discard unsaved changes.
     * @return true if the user closed the document, otherwise false.
     */
    void close(std::function<void(bool)> callback, bool allowDestroy = false, bool allowCancel = true,
               bool forceClose = false);

    // Menu edit
    void showSettings();

private:
    void onSettingsChanged(SettingsGroup changed);

public:
    // Menu Help
    void showAbout();
    void showGtkDemo();

    /**
     * @brief Update the Cursor and the Toolbar based on the active color
     *
     */
    void toolColorChanged() override;
    /**
     * @brief Change the color of the current selection based on the active Tool
     *
     */
    void changeColorOfSelection() override;
    /// Asynchronously re-render all selected TexImage elements in `color`.
    void recolorSelectedTexImages(Color color);
    void toolChanged() override;
    /// Set the state of the shape kind actions from the active tool
    void updateShapeKindActions();
    void toolSizeChanged() override;
    void toolFillChanged() override;
    void toolLineStyleChanged() override;
    void toolShapeSettingsChanged() override;
    void eraserTypeChanged() override;

    void selectTool(ToolType type);
    /// Selects a tool of the tool registry by its id. @return false if there is no such tool
    bool selectTool(std::string_view id);
    /// Select the Shape tool drawing `kind` (the shape actions, shortcuts and toolbar items)
    void selectShapeTool(ShapeToolKind kind);
    /// Eyedropper: the next click on a page sets the tool color to the color rendered under the pointer
    void beginColorPick();
    void selectDefaultTool();

    void fontChanged(const XojFont& font);  ///< Set the font after the user selected a font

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

    void setToolDrawingType(DrawingType type);

    void paperTemplate();
    void paperFormat();
    void changePageBackgroundColor();
    void updateBackgroundSizeButton();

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

    void addDefaultPage(const std::optional<PageTemplateSettings>& pageTemplate, Document* doc = nullptr);
    void duplicatePage();
    void insertNewPage(size_t position, bool automatedInsertion = false);
    void appendNewPdfPages();
    /// Asks for a PDF file and its pages, and where to insert them
    void insertPdfPages();
    /// Inserts the given pages (0-based) of a PDF file at the given position. Returns an error message, empty upon
    /// success.
    std::string insertPdfPages(const fs::path& file, const std::vector<size_t>& pdfPages, size_t position);
    void insertPage(const PageRef& page, size_t position, bool shouldScrollToPage = true);
    void deletePage();
    /// Deletes these pages (0-based), whatever is selected, as one undo step, and stays on the current page if that is
    /// not one of them. Deletes nothing and returns false if a page does not exist or none would be left.
    bool deletePages(std::vector<size_t> pages);
    /// Removes the set square or compass if it lies on this view, which is about to be destroyed
    void onPageViewRemoved(const XojPageView* view);
    void movePageTowardsBeginning();
    void movePageTowardsEnd();
    /// Moves sortedOldIndices as a contiguous block to before insertBeforeIndex with a single undo action.
    void movePages(std::vector<size_t> sortedOldIndices, size_t insertBeforeIndex);
    /// Rotates whole pages: background, annotations and page format
    /// @param degreesCW 90, 180 or 270
    void rotatePages(const std::vector<size_t>& pageNumbers, int degreesCW);
    /// Turns and resizes pages, as one undo step. Tells the user if it does not work.
    void transformPages(const std::vector<size_t>& pageNumbers, const xoj::PageChange& change);
    /// Returns sidebar multi-selection if non-empty, otherwise {getCurrentPageNo()} if valid.
    std::vector<size_t> getSelectedPageIndices() const;
    void exportSelectedPages();
    /// The export dialog, for all pages or with some of them selected
    void showExportDialog(std::optional<std::vector<size_t>> preselectedPages);

    /**
     * Ask the user whether a page with the given id
     * should be added to the document.
     */
    void askInsertPdfPage(size_t pdfPage);

    /**
     * Disable / enable page action buttons
     */
    void updatePageActions();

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

    void enableAutosave(bool enable);
    /// The autosave timer has fired: saves now, or once the gesture running on the canvas is over
    void autosaveDue();

    /// Like clearSelection(keepFocus), and ends the text editing
    void clearSelectionEndText(bool keepFocus = false);

    /**
     * Gives the document what is held outside of it, for something that only looks at it: the selection ends, the text
     * being typed is written back while its editor stays open.
     */
    void settleForOutput();
    /// settleForOutput(), and hands the document to a print or an export
    [[nodiscard]] OutputSource handToOutput();
    /// XournalView::endGesturesHoldingElements()
    void endGesturesHoldingElements();
    /// Whether a job holds the application: see block()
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

    void setToolSize(ToolSize size);

    /**
     * Change the line style of the PEN if select, or of selected elements if any
     * Otherwise, select the PEN tool and set its linestyle
     */
    void setLineStyle(const std::string& style);

    /**
     * Change the eraser type. If the eraser is not selected, select it as well.
     */
    void setEraserType(EraserType type);

    void setFill(bool fill);

    TextEditor* getTextEditor();

    GladeSearchpath* getGladeSearchPath() const;

    void disableSidebarTmp(bool disabled);

    XournalScheduler* getScheduler() const;

    void block(const std::string& name);
    void unblock(const std::string& name);
    /// The blocking job failed: closing the document, if asked for meanwhile, would hide that. Unless it is forced.
    void cancelWaitingCloses();

    /// Where to autosave `document`: over its last autosave, else to a new file, as others may have been left behind
    fs::path chooseAutosaveFile(const fs::path& document);
    /// An autosave is about to be written. From here on it is found if the program is killed. In the job's thread.
    void announceAutosave(const AutosaveRecord::Work& work);
    /// The autosave is written: deletes the last one if it is another file. In the job's thread.
    void setLastAutosaveFile(const AutosaveRecord::Work& work, uint64_t contentId);
    /// The UI thread hears of the autosave. `contentId` and `state` are those of the document it was made of.
    void autosaveFinished(uint64_t contentId, UndoRedoHandler::StateId state);
    /// From here on, nothing is offered after a crash until the next autosave
    void deleteLastAutosaveFile();
    void setClipboardHandlerSelection(EditSelection* selection);

    void addChangedDocumentListener(DocumentListener* dl);
    void removeChangedDocumentListener(DocumentListener* dl);

    Settings* getSettings() const;
    ToolHandler* getToolHandler() const;
    ZoomControl* getZoomControl() const;
    Document* getDocument() const;
    UndoRedoHandler* getUndoRedoHandler() const;
    MainWindow* getWindow() const;
    /// The contextual style bar (text editor, selection or tool)
    xoj::stylebar::StyleBarController* getStyleBarController() const;

    /// Tells every style bar that its state may have changed
    void notifyStyleBars();

    /// Sets the TEXT_BOLD .. TEXT_SUBSCRIPT toggles to the formatting a new text box starts with (the Text tool's
    /// session defaults, see ToolHandler::getTextDefaultBold)
    void syncTextDefaultActions();
    GtkWindow* getGtkWindow() const;
    ScrollHandler* getScrollHandler() const;
    PageRef getCurrentPage();
    size_t getCurrentPageNo() const;
    XournalppCursor* getCursor() const;
    Sidebar* getSidebar() const;
    SearchBar* getSearchBar() const;
    AudioController* getAudioController() const;
    PageTypeHandler* getPageTypes() const;
    PageBackgroundChangeController* getPageBackgroundChangeController() const;
    LayerController* getLayerController() const;
    PluginController* getPluginController() const;
    const Palette& getPalette() const;

    bool copy();
    bool cut();
    bool paste();

    void help();

    void selectAlpha(OpacityFeature feature);


public:
    // UndoRedoListener interface
    void undoRedoChanged() override;
    void undoRedoPageChanged(PageRef page) override;

public:
    // ProgressListener interface
    void setMaximumState(size_t max) override;
    void setCurrentState(size_t state) override;

public:
    // ClipboardListener interface
    void clipboardCutCopyEnabled(bool enabled) override;
    void clipboardPasteEnabled(bool enabled) override;
    void clipboardPasteText(std::string text) override;
    void clipboardPasteImage(GdkPixbuf* img) override;
    void clipboardPasteImageData(std::string data) override;
    void clipboardPasteXournal(ObjectInputStream& in) override;
    void deleteSelection() override;

    void clipboardPaste(ElementPtr e, double offsetX = 0.0, double offsetY = 0.0);
    void pasteImage(std::unique_ptr<Image> image, double offsetX = 0.0, double offsetY = 0.0);

public:
    WindowTitle& getWindowTitle() const { return *windowTitle; }
    /// The commands which are added while the program runs, for example by plugins
    CommandRegistry& getCommands() const { return *commands; }
    xoj::events::AppEvents& getEvents() const { return *events; }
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

    void showFontDialog();
    void showColorChooserDialog();

    void fileLoaded(int scrollToPage = -1);

    void eraserSizeChanged();
    void penSizeChanged();
    void highlighterSizeChanged();

    static bool checkChangedDocument(Control* control);
    static bool autosaveCallback(Control* control);
    void startAutosave();

    /// Goes to the page and the zoom of the last time, once the document is processed
    void loadMetadata(MetadataEntry md);

    void saveImpl(bool saveAs, std::function<void(bool)> callback);

private:
    /// Removes these pages, given in ascending order, and records that as one undo step
    void removePages(const std::vector<size_t>& pages);
    /// Updates the view after removePages() and shows the page
    void showPageAfterDelete(size_t page);

    /// Ends what the present tool has going on before another one is selected
    void prepareToolChange(bool toSelectTool);

    void editLinkOfWords(const TextEditor& editor);

    struct GuiLoadBenchmark {
        gint64 startedUs;
        fs::path filepath;
        bool documentInstalled = false;
        bool quitAfterReport = false;
    };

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

    struct MissingPdfData;
    /**
     * Prompt the user that the PDF background is missing and offer solution options
     */
    void promptMissingPdf(MissingPdfData& missingPdf, const fs::path& filepath);

    /**
     * Handle the response from the missing PDF dialog
     */
    void missingPdfDialogResponseHandler(fs::path proposedPdfFilepath, int responseId);

    /**
     * "Closes" the document, preparing the editor for a new document.
     */
    void closeDocument();
    /// The restored document is on disk elsewhere (at `savedTo`, or in an autosave), or was discarded
    void removeRestoredWork(const fs::path& savedTo = {});
    /// Another document is open. The files stay, to be offered again
    void releaseRestoredWork();

    /**
     * Forcibly replaces the opened document.
     * WARNING: Be sure the active document has been saved (or discarded) before calling replaceDocument()
     */
    void replaceDocument(std::unique_ptr<Document> doc, int scrollToPage);

    /**
     * Asynchronously opens the provided path and parse it as a .xopp or .xoj file. Then forcibly replaces the currently
     * opened document with the new one. Asks the user in case of doubts (e.g. wrong file version) and aborts if the
     * document was not correctly and entirely parsed. Calls callback afterwards, with boolean parameter true on
     * success. WARNING: Be sure the active document has been saved (or discarded) before calling openXoppFile()
     *
     * @param restoredDocument If the file is an emergency save or an autosave: the path of the document it was made of
     */
    void openXoppFile(fs::path filepath, int scrollToPage, std::function<void(bool)> callback,
                      std::optional<fs::path> restoredDocument = std::nullopt);

    /**
     * Opens the provided path and parse it as a PDF file. Then forcibly replaces the currently opened document with a
     * new one based on the PDF. WARNING: Be sure the active document has been saved (or discarded) before calling
     * openPdfFile()
     *
     * @return true on success
     */
    bool openPdfFile(fs::path filepath, bool attachToDocument, int scrollToPage);

    /**
     * Opens the provided path and parse it as a PNG file. Then forcibly replaces the currently opened document with a
     * new one based on the PNG. WARNING: Be sure the active document has been saved (or discarded) before calling
     * openPngFile()
     *
     * @return true on success
     */
    bool openPngFile(fs::path filepath, bool attachToDocument, int scrollToPage);

    /**
     * Opens the provided path and parse it as a .xopt template  file. Then forcibly replaces the currently opened
     * document with a new one based on the template. WARNING: Be sure the active document has been saved (or discarded)
     * before calling openXoptFile()
     *
     * @return true on success
     */
    bool openXoptFile(fs::path filepath);

    /**
     * @brief Get the pen line style to select in the toolbar
     *
     * @return style to select, empty if no style should be selected (active
     * selection with differing line styles)
     */
    auto getLineStyleToSelect() -> std::optional<std::string> const;

    // Created first: the listeners of the tool handler may fire while the other members are built
    std::unique_ptr<xoj::stylebar::StyleBarController> styleBarController;

    UndoRedoHandler* undoRedo = nullptr;
    /// Made first, so that everything can note its changes from the start
    std::unique_ptr<xoj::events::AppEvents> events;
    std::unique_ptr<xoj::events::DocumentEventSource> documentEvents;
    /// Of the undo history, in the order in which they run
    xoj::util::Registration boundArrows;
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

    /**
     * Our clipboard abstraction
     */
    ClipboardHandler* clipboardHandler = nullptr;
    xoj::util::Registration settingsSubscription;

    /**
     * The autosave handler ID
     */
    guint autosaveTimeout = 0;
    /// An autosave does not stall a running gesture
    PostponedWhileBusy postponedAutosave;
    std::mutex autosaveFileMutex;   ///< Protects the following ones
    AutosaveRecord autosaveRecord;  ///< Names the last autosave
    uint64_t autosavedContent = 0;  ///< The document it was made of
    bool autosaveIsNews = false;    ///< It was written, but autosaveFinished() was not called yet
    std::string restoredRecordId;   ///< Of the record in restoredWork

    void deleteAutosaveFile(const fs::path& file);
    /// Tells the crash handler which autosave belongs to the open document
    void updateEmergencyRecord();
    std::optional<UndoRedoHandler::StateId> reportedAutosaveFailure;

    /// What the current document was restored from, as long as it is not saved: the only copy on disk
    std::optional<RestoredWork> restoredWork;
    /// The user chose to close the document without saving it
    bool restoredWorkDiscarded = false;
    std::unique_ptr<WorkRecovery> workRecovery;

    XournalScheduler* scheduler;

    /**
     * State / Blocking attributes
     */
    GtkWidget* statusbar = nullptr;
    GtkLabel* lbState = nullptr;
    GtkProgressBar* pgState = nullptr;
    size_t maxState = 0;
    /// The names of the blocking jobs queued or running: the window stays blocked until the last one is done
    std::vector<std::string> blockers;
    std::vector<std::function<void()>> waitingForUnblock;  ///< See runWhenUnblocked()
    std::vector<std::function<void()>> waitingForWindow;   ///< See runWhenWindowIsShown()
    bool isWindowShown = false;
    /// The arguments of a close() that came while a blocking job was running
    struct WaitingClose {
        std::function<void(bool)> callback;
        bool allowDestroy;
        bool allowCancel;
        bool forceClose;
    };
    /// Run once the job is done
    std::vector<WaitingClose> waitingCloses;
    /// A quit is waiting for a job or for the user's answer: further requests change nothing
    bool quitPending = false;

    GladeSearchpath* gladeSearchPath;

    MetadataManager* metadata;

    PageTypeHandler* pageTypes;

    std::unique_ptr<PageBackgroundChangeController> pageBackgroundChangeController;

    LayerController* layerController;

    std::unique_ptr<GeometryTool> geometryTool;
    std::unique_ptr<GeometryToolController> geometryToolController;

    std::unique_ptr<NavigationHistory> navHistory;

    /// Makes the classes for the document's file and connects them. Each uses only those above it.
    void createFileClasses();
    std::unique_ptr<FileDialogs> dialogs;
    std::unique_ptr<WindowTitle> windowTitle;

    std::unique_ptr<CommandRegistry> commands;
    std::unique_ptr<PlaceholderRegistry> placeholders;

    /**
     * Manage all Xournal++ plugins
     */
    PluginController* pluginController;

    std::unique_ptr<ActionDatabase> actionDB;
    std::optional<GuiLoadBenchmark> guiLoadBenchmark;
    template <Action a>
    friend struct ActionProperties;

    // Keep after the ActionDatabase so it is destroyed first: ~AudioController refers to the ActionDatabase
    std::unique_ptr<AudioController> audioController;

    std::unique_ptr<PrintHandler::PrintSession> printSession;
    xoj::util::GObjectSPtr<GCancellable> fontDialogCancellable;
    xoj::util::GObjectSPtr<GCancellable> colorDialogCancellable;
    xoj::util::GObjectSPtr<GCancellable> latexRecolorCancellable;
    xoj::util::AliveFlag aliveFlag;
};
