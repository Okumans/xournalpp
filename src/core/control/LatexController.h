/*
 * Xournal++
 *
 * Controller for Latex stuff
 *
 * @author W Brenna
 * http://wbrenna.ca
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>    // for unique_ptr
#include <optional>  // for optional
#include <string>  // for string
#include <vector>  // for vector

#include <gio/gio.h>      // for GAsyncResult, GCancellable
#include <glib-object.h>  // for GObject
#include <gtk/gtk.h>      // for GtkTextBuffer

#include "control/latex/LatexGenerator.h"  // for LatexGenerator
#include "gui/dialog/AbstractLatexDialog.h"
#include "model/Ids.h"      // for ElementId
#include "model/PageRef.h"  // for PageRef
#include "util/Color.h"     // for Color
#include "util/raii/AliveFlag.h"
#include "util/raii/GObjectSPtr.h"

#include "filesystem.h"  // for path

class Control;
class Element;
class TexImage;
class ToolUi;
class UndoRedoHandler;
class Document;
class XojPageView;
class Layer;
class RectangularElement;
class LatexSettings;
class IntEdLatexDialog;

class LatexController final {
public:
    LatexController() = delete;
    LatexController(const LatexController& other) = delete;
    LatexController& operator=(const LatexController& other) = delete;
    LatexController(Control* control);
    ~LatexController();

public:
    /**
     * Open a LatexDialog, wait for the user to provide the LaTeX formula, and
     * insert the rendered formula into the document at the given position if
     * the supplied LaTeX is valid.
     * An existing text or latex element at the given position is replaced.
     *
     * @param color of a new formula; without one, that of the LaTeX tool
     */
    static void insertLatex(PageRef page, Control* ctrl, double x, double y, std::optional<Color> color = {});

    /// What recoloring needs. `alive` says whether the others are still there
    struct RecolorContext {
        xoj::util::AliveToken alive;
        Document& doc;
        UndoRedoHandler& undoRedo;
        const LatexSettings& settings;
        /// Shows the result and the errors
        ToolUi& ui;
    };
    /**
     * Asynchronously re-render the formulas of the given elements in `newColor`, keeping each element's latest
     * transformation matrix and recording a single combined TexRecolorUndoAction on completion.
     */
    static void recolor(const RecolorContext& context, PageRef page, const std::vector<const Element*>& elements,
                        Color newColor, xoj::util::GObjectSPtr<GCancellable> cancellable);

private:
    /**
     * Provides information about whether a particular dependency was found or not.
     */
    class FindDependencyStatus {
    public:
        FindDependencyStatus(bool success, std::string errorMsg): success(success), errorMsg(std::move(errorMsg)) {};
        bool success;
        std::string errorMsg;
    };

    /**
     * Set the required LaTeX files, returning false if at least one of them is not found.
     */
    LatexController::FindDependencyStatus findTexDependencies();

    /**
     * Asynchronously runs the LaTeX command and then updates the TeX image with
     * the given LaTeX string. If the preview is already being updated, then
     * this method will be a no-op.
     */
    void triggerImageUpdate(const std::string& texString);

    /**
     * Show the LaTex Editor dialog and process its output
     */
    static void showTexEditDialog(std::unique_ptr<LatexController> texCtrl);

    /**
     * Signal handler, updates the rendered image when the text in the editor
     * changes.
     */
    static void handleTexChanged(LatexController* self);

    /**
     * Updates the display once the PDF file is generated.
     *
     * If the Latex text has changed since the last update, triggerPreviewUpdate
     * will be called again.
     */
    static void onPdfRenderComplete(GObject* procObj, GAsyncResult* res, gpointer data);

    void updateStatus();
    bool isUpdating();

    /**
     * Load the preview PDF from disk and create a TexImage object.
     */
    std::unique_ptr<TexImage> loadRendered(std::string renderedTex);

    /**
     * Insert the generated preview TexImage into the current page.
     */
    void insertTexImage();

private:
    Control* control = nullptr;
    LatexSettings const& settings;

    /**
     * The contents of the latex template, loaded from disk.
     */
    std::string latexTemplate;

    /**
     * LaTex editor dialog
     */
    AbstractLatexDialog* dlg = nullptr;
    friend class AbstractLatexDialog;
    friend class ExtEdLatexDialog;
    friend class IntEdLatexDialog;
    friend struct LatexControllerTestPeer;

    /**
     * Tex binary full path
     */
    fs::path pdflatexPath;

    /**
     * The original TeX string when the dialog was opened, or the empty string
     * if creating a new LaTeX element.
     */
    std::string initialTex;

    /**
     * The last TeX string shown in the preview.
     */
    std::string lastPreviewedTex;

    /**
     * Whether a preview is currently being generated.
     */
    xoj::util::GObjectSPtr<GCancellable> updatingCancellable;

    /**
     * The output of the last run of the
     * TeX command.
     */
    std::string texProcessOutput;

    /**
     * Whether the current TeX string is valid.
     */
    bool isValidTex = false;

    /**
     * X-Position
     */
    double posx = 0;

    /**
     * Y-Position
     */
    double posy = 0;

    /**
     * Selected Page
     */
    PageRef page;


    /**
     * The directory in which the LaTeX files will be generated. Note that this
     * should be within a system temporary directory.
     */
    fs::path texTmpDir;

    /**
     * The formula or text which the new formula takes the place of. ElementId::NONE: it is an additional one
     */
    ElementId editedElement = ElementId::NONE;

    /**
     * Whether that is a formula
     */
    bool editsFormula = false;

    /**
     * The controller owns the rendered preview in order to be able to delete it
     * when a new render is created
     */
    std::unique_ptr<TexImage> temporaryRender;

    LatexGenerator generator;
    Color renderColor = Colors::black;
    xoj::util::AliveFlag aliveFlag;
};
