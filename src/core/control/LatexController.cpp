#include "LatexController.h"

#include <algorithm>  // for any_of
#include <atomic>     // for atomic
#include <cstdint>    // for uint64_t
#include <cstdlib>    // for free
#include <fstream>    // for ifstream, basic_istream
#include <iterator>   // for istreambuf_iterator, ope...
#include <limits>     // for numeric_limits
#include <memory>     // for unique_ptr, allocator
#include <mutex>      // for unique_lock
#include <optional>   // for optional
#include <shared_mutex>
#include <system_error>
#include <utility>  // for move
#include <variant>  // for get_if

#include <glib.h>  // for g_error_free, g_error_ma...

#include "control/Tool.h"                    // for Tool
#include "control/ToolEnums.h"               // for TOOL_TEXT
#include "control/ToolHandler.h"             // for ToolHandler
#include "control/latex/LatexGenerator.h"    // for LatexGenerator::GenError
#include "control/settings/LatexSettings.h"  // for LatexSettings
#include "control/settings/Settings.h"       // for Settings
#include "control/tools/EditSelection.h"     // for EditSelection
#include "gui/Layout.h"                      // for Layout
#include "gui/MainWindow.h"                  // for MainWindow
#include "gui/PageView.h"                    // for XojPageView
#include "gui/XournalView.h"                 // for XournalView
#include "gui/dialog/ExtEdLatexDialog.h"     // for ExtEdLatexDialog
#include "gui/dialog/IntEdLatexDialog.h"     // for IntEdLatexDialog
#include "model/Document.h"                  // for Document
#include "model/Layer.h"                     // for Layer
#include "model/RectangularElement.h"        // for RectangularElement
#include "model/TexImage.h"                  // for TexImage
#include "model/Text.h"                      // for Text
#include "model/XojPage.h"                   // for XojPage
#include "undo/DeleteUndoAction.h"           // for DeleteUndoAction
#include "undo/GroupUndoAction.h"            // for GroupUndoAction
#include "undo/InsertUndoAction.h"           // for InsertUndoAction
#include "undo/TexRecolorUndoAction.h"       // for TexRecolorUndoAction
#include "undo/UndoRedoHandler.h"            // for UndoRedoHandler
#include "util/Assert.h"                     // for xoj_assert
#include "util/Color.h"                      // for Color, get_color_contrast
#include "util/PathUtil.h"                   // for ensureFolderExists, getT...
#include "util/PlaceholderString.h"          // for PlaceholderString
#include "util/PopupWindowWrapper.h"         // for PopupWindowWrapper
#include "util/Rectangle.h"                  // for Rectangle
#include "util/Util.h"                       // for npos
#include "util/XojMsgBox.h"                  // for XojMsgBox
#include "util/i18n.h"                       // for FS, _, _F, N_
#include "util/raii/CStringWrapper.h"        // for OwnedCString
#include "util/raii/GLibGuards.h"            // for GErrorGuard
#include "util/safe_casts.h"                 // for round_cast

#include "Control.h"  // for Control

using std::string;

namespace {
constexpr Color LIGHT_PREVIEW_BACKGROUND = Colors::white;
constexpr Color DARK_PREVIEW_BACKGROUND = Colors::black;

fs::path createSessionTempDir() {
    static std::atomic<uint64_t> sessionCounter{0};
    return Util::getTmpDirSubfolder("tex") / ("session-" + std::to_string(++sessionCounter));
}

struct RenderAsyncState {
    xoj::util::AliveToken alive;
    LatexController* self;
    xoj::util::GObjectSPtr<GSubprocess> proc;
};

std::optional<std::string> loadLatexTemplate(const fs::path& templatePath, std::string& outError) {
    if (!fs::is_regular_file(templatePath)) {
        outError = _("Global template file is not a regular file. Please check your settings. ");
        return std::nullopt;
    }
    std::ifstream is(templatePath, std::ios_base::binary);
    if (!is.is_open()) {
        g_message("%s", templatePath.string().c_str());
        outError = _("Global template file does not exist. Please check your settings.");
        return std::nullopt;
    }
    std::string contents(std::istreambuf_iterator<char>(is), {});
    if (!is.good()) {
        outError = _("Failed to read global template file. Please check your settings.");
        return std::nullopt;
    }
    return contents;
}

bool isTexImageStillOwned(Control* control, const PageRef& page, const TexImage* tex) {
    if (!tex) {
        return false;
    }
    if (MainWindow* win = control ? control->getWindow() : nullptr) {
        if (XournalView* xournal = win->getXournal()) {
            if (EditSelection* sel = xournal->getSelection()) {
                for (const Element* e: sel->getElementsView()) {
                    if (e == tex) {
                        return true;
                    }
                }
            }
        }
    }
    if (page) {
        for (const Layer* l: page->getLayersView()) {
            for (const Element* e: l->getElementsView()) {
                if (e == tex) {
                    return true;
                }
            }
        }
    }
    return false;
}

struct RecolorJob {
    struct PendingEntry {
        TexImage* element = nullptr;
        std::string newBytes;
    };

    xoj::util::AliveToken alive;
    Control* control = nullptr;
    PageRef page;
    std::vector<TexImage*> targets;
    Color newColor = Colors::black;
    xoj::util::GObjectSPtr<GCancellable> cancellable;
    std::string latexTemplate;
    LatexGenerator generator;
    fs::path tmpDir;
    size_t index = 0;
    std::vector<PendingEntry> pendingEntries;
    xoj::util::GObjectSPtr<GSubprocess> currentProc;

    RecolorJob(const LatexSettings& settings): generator(settings), tmpDir(createSessionTempDir()) {
        Util::ensureFolderExists(tmpDir);
    }
    ~RecolorJob() {
        std::error_code ec;
        fs::remove_all(tmpDir, ec);
    }
};

void commitRecolorEntries(const std::shared_ptr<RecolorJob>& job) {
    if (job->pendingEntries.empty() || !job->alive || !job->control ||
        (job->cancellable && g_cancellable_is_cancelled(job->cancellable.get()))) {
        return;
    }

    Document* doc = job->control->getDocument();
    if (!doc) {
        return;
    }

    std::vector<TexRecolorUndoAction::Entry> undoEntries;
    std::vector<TexImage*> updated;
    undoEntries.reserve(job->pendingEntries.size());
    updated.reserve(job->pendingEntries.size());

    {
        std::unique_lock<Document> lock(*doc);
        for (auto& pending: job->pendingEntries) {
            TexImage* tex = pending.element;
            if (!isTexImageStillOwned(job->control, job->page, tex)) {
                continue;
            }
            std::string oldBytes = tex->getBinaryData();
            const Color oldColor = tex->getColor();
            if (!tex->loadData(std::string(pending.newBytes))) {
                g_warning("LatexController: failed to load validated LaTeX render data for element; skipping");
                continue;
            }
            tex->setColor(job->newColor);
            (void)tex->getBoundingBox();
            updated.push_back(tex);
            undoEntries.push_back(TexRecolorUndoAction::Entry{tex, std::move(oldBytes), oldColor, tex->getBinaryData(),
                                                              job->newColor});
        }
    }

    if (undoEntries.empty()) {
        return;
    }

    job->control->getUndoRedoHandler()->addUndoAction(
            std::make_unique<TexRecolorUndoAction>(job->page, std::move(undoEntries)));

    if (job->page) {
        for (TexImage* tex: updated) {
            job->page->fireElementChanged(tex);
        }
    }

    if (MainWindow* win = job->control->getWindow()) {
        if (XournalView* xournal = win->getXournal()) {
            if (EditSelection* sel = xournal->getSelection()) {
                const auto selView = sel->getElementsView();
                const bool touchesSelection =
                        std::any_of(updated.begin(), updated.end(), [&selView](const TexImage* t) {
                            for (const Element* e: selView) {
                                if (e == t) {
                                    return true;
                                }
                            }
                            return false;
                        });
                if (touchesSelection) {
                    sel->invalidateRenderBuffer();
                    xournal->repaintSelection();
                }
            }
        }
    }
    job->control->notifyStyleBars();
}

void runNextRecolorTarget(std::shared_ptr<RecolorJob> job);

void onRecolorTargetComplete(GObject* procObj, GAsyncResult* res, gpointer data) {
    std::unique_ptr<std::shared_ptr<RecolorJob>> holder(static_cast<std::shared_ptr<RecolorJob>*>(data));
    std::shared_ptr<RecolorJob> job = std::move(*holder);
    GSubprocess* proc = G_SUBPROCESS(procObj);

    xoj::util::GErrorGuard err{};
    char* procStdoutPtr = nullptr;
    const bool procExited =
            g_subprocess_communicate_utf8_finish(proc, res, &procStdoutPtr, nullptr, xoj::util::out_ptr(err));
    auto procStdout = xoj::util::OwnedCString::assumeOwnership(procStdoutPtr);
    job->currentProc.reset();

    if (!job->alive || (job->cancellable && g_cancellable_is_cancelled(job->cancellable.get()))) {
        return;
    }

    if (err && g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
        return;
    }

    if (err) {
        if (!g_error_matches(err.get(), G_SPAWN_EXIT_ERROR, 1)) {
            string message =
                    FS(_F("Latex generation encountered an error: {1} (exit code: {2})") % err->message % err->code);
            XojMsgBox::showErrorToUser(job->control->getGtkWindow(), message);
        } else {
            XojMsgBox::showErrorToUser(job->control->getGtkWindow(), _("Could not recolor LaTeX formula."));
        }
        ++job->index;
        runNextRecolorTarget(std::move(job));
        return;
    }

    if (procExited && g_subprocess_get_exit_status(proc) != 0) {
        XojMsgBox::showErrorToUser(job->control->getGtkWindow(), _("Could not recolor LaTeX formula."));
        ++job->index;
        runNextRecolorTarget(std::move(job));
        return;
    }

    fs::path pdfPath = job->tmpDir / "tex.pdf";
    auto contents = Util::readString(pdfPath, true, std::ios::binary);
    std::error_code ec;
    fs::remove(pdfPath, ec);

    if (!contents) {
        XojMsgBox::showErrorToUser(job->control->getGtkWindow(), FS(_F("Could not load LaTeX PDF file")));
        ++job->index;
        runNextRecolorTarget(std::move(job));
        return;
    }

    TexImage* tex = job->targets[job->index];
    TexImage probe;
    GError* loadErr = nullptr;
    const bool valid = probe.loadData(std::string(*contents), &loadErr);
    if (loadErr != nullptr) {
        const string message = FS(_F("Could not load LaTeX PDF file: {1}") % loadErr->message);
        XojMsgBox::showErrorToUser(job->control->getGtkWindow(), message);
        g_error_free(loadErr);
    } else if (!valid || (!probe.getPdf() && !probe.getImage())) {
        XojMsgBox::showErrorToUser(job->control->getGtkWindow(), FS(_F("Could not load LaTeX PDF file")));
    } else {
        job->pendingEntries.push_back(RecolorJob::PendingEntry{tex, std::move(*contents)});
    }

    ++job->index;
    runNextRecolorTarget(std::move(job));
}

void runNextRecolorTarget(std::shared_ptr<RecolorJob> job) {
    if (!job->alive || (job->cancellable && g_cancellable_is_cancelled(job->cancellable.get()))) {
        return;
    }

    Document* doc = job->control->getDocument();
    while (job->index < job->targets.size()) {
        TexImage* tex = job->targets[job->index];
        std::string texText;
        bool alive = false;
        if (doc) {
            std::shared_lock<Document> lock(*doc);
            if (isTexImageStillOwned(job->control, job->page, tex)) {
                texText = tex->getText();
                alive = true;
            }
        }
        if (!alive) {
            ++job->index;
            continue;
        }

        const std::string texContents = LatexGenerator::templateSub(texText, job->latexTemplate, job->newColor);
        auto result = job->generator.asyncRun(job->tmpDir, texContents);
        if (auto* err = std::get_if<LatexGenerator::GenError>(&result)) {
            XojMsgBox::showErrorToUser(job->control->getGtkWindow(), err->message);
            commitRecolorEntries(job);
            return;
        } else if (auto** procPtr = std::get_if<GSubprocess*>(&result)) {
            job->currentProc.reset(*procPtr, xoj::util::adopt);
            auto* holder = new std::shared_ptr<RecolorJob>(job);
            g_subprocess_communicate_utf8_async(job->currentProc.get(), nullptr, job->cancellable.get(),
                                                reinterpret_cast<GAsyncReadyCallback>(onRecolorTargetComplete), holder);
            return;
        }
        ++job->index;
    }

    commitRecolorEntries(job);
}
}  // namespace

LatexController::LatexController(Control* control):
        control(control),
        settings(control->getSettings()->latexSettings),
        texTmpDir(createSessionTempDir()),
        generator(settings) {
    Util::ensureFolderExists(this->texTmpDir);
}

LatexController::~LatexController() {
    aliveFlag.invalidate();
    if (updatingCancellable) {
        g_cancellable_cancel(updatingCancellable.get());
        updatingCancellable.reset();
    }

    std::error_code ec;
    fs::remove_all(this->texTmpDir, ec);

    this->control = nullptr;
}

/**
 * Find the tex executable, return false if not found
 */
auto LatexController::findTexDependencies() -> LatexController::FindDependencyStatus {
    std::string errMsg;
    auto loaded = loadLatexTemplate(this->settings.globalTemplatePath, errMsg);
    if (!loaded) {
        return LatexController::FindDependencyStatus(false, errMsg);
    }
    this->latexTemplate = std::move(*loaded);
    return LatexController::FindDependencyStatus(true, "");
}


void LatexController::showTexEditDialog(std::unique_ptr<LatexController> ctrl) {
    LatexController* texCtrl = ctrl.get();
    if (ctrl->settings.useExternalEditor) {
        xoj::popup::PopupWindowWrapper<ExtEdLatexDialog> popup(texCtrl->control->getGladeSearchPath(), std::move(ctrl));

        popup.show(GTK_WINDOW(texCtrl->control->getWindow()->getWindow()));
    } else {
        xoj::popup::PopupWindowWrapper<IntEdLatexDialog> popup(texCtrl->control->getGladeSearchPath(), std::move(ctrl));

        popup.show(GTK_WINDOW(texCtrl->control->getWindow()->getWindow()));
    }
}

void LatexController::triggerImageUpdate(const string& texString) {
    if (isUpdating()) {
        return;
    }

    Color textColor = this->renderColor;

    // Determine a background color that has enough contrast with the text color:
    if (Util::get_color_contrast(textColor, LIGHT_PREVIEW_BACKGROUND) > 0.5) {
        dlg->setPreviewBackgroundColor(LIGHT_PREVIEW_BACKGROUND);
    } else {
        dlg->setPreviewBackgroundColor(DARK_PREVIEW_BACKGROUND);
    }

    lastPreviewedTex = texString;
    const std::string texContents = LatexGenerator::templateSub(texString, latexTemplate, textColor);
    auto result = generator.asyncRun(texTmpDir, texContents);
    if (auto* err = std::get_if<LatexGenerator::GenError>(&result)) {
        XojMsgBox::showErrorToUser(control->getGtkWindow(), err->message);
        // The render there is belongs to an earlier text
        isValidTex = false;
    } else if (auto** procPtr = std::get_if<GSubprocess*>(&result)) {
        // Take ownership of the GSubprocess* returned by asyncRun() so cancellation or early return never leaks it.
        xoj::util::GObjectSPtr<GSubprocess> proc(*procPtr, xoj::util::adopt);
        updatingCancellable.reset(g_cancellable_new(), xoj::util::adopt);
        auto* state = new RenderAsyncState{aliveFlag.token(), this, proc};
        g_subprocess_communicate_utf8_async(proc.get(), nullptr, updatingCancellable.get(),
                                            reinterpret_cast<GAsyncReadyCallback>(onPdfRenderComplete), state);
    }

    updateStatus();
}

/**
 * Text-changed handler: when the Buffer in the dialog changes, this handler
 * removes the previous existing render and creates a new one. We need to do it
 * through 'self' because signal handlers cannot directly access non-static
 * methods and non-static fields such as 'dlg' so we need to wrap all the dlg
 * method inside small methods in 'self'. To improve performance, we render the
 * text asynchronously.
 */
void LatexController::handleTexChanged(LatexController* self) {
    self->triggerImageUpdate(self->dlg->getBufferContents());
}

void LatexController::onPdfRenderComplete(GObject* procObj, GAsyncResult* res, gpointer data) {
    std::unique_ptr<RenderAsyncState> state(static_cast<RenderAsyncState*>(data));
    GSubprocess* proc = G_SUBPROCESS(procObj);

    xoj::util::GErrorGuard err{};
    char* procStdoutPtr = nullptr;
    // Stdout and stderr should be merged.
    const bool procExited =
            g_subprocess_communicate_utf8_finish(proc, res, &procStdoutPtr, nullptr, xoj::util::out_ptr(err));
    auto procStdout = xoj::util::OwnedCString::assumeOwnership(procStdoutPtr);

    if (!state->alive) {
        return;
    }

    if (err && g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
        // The render was cancelled; clear cancellable if still active, without leaking proc.
        state->self->updatingCancellable.reset();
        return;
    }

    auto* self = state->self;
    if (procStdout) {
        self->texProcessOutput = procStdout.get();
    } else {
        g_warning("latex command: no stdout stream");
    }

    if (err) {
        if (!g_error_matches(err.get(), G_SPAWN_EXIT_ERROR, 1)) {
            // The error was not caused by invalid LaTeX.
            string message =
                    FS(_F("Latex generation encountered an error: {1} (exit code: {2})") % err->message % err->code);
            XojMsgBox::showErrorToUser(self->control->getGtkWindow(), message);
        }

        self->isValidTex = false;
    } else if (procExited && g_subprocess_get_exit_status(proc) != 0) {
        // Command exited with non-zero exit status.
        self->isValidTex = false;
    } else {
        self->isValidTex = true;
    }

    // Delete the PDF if the TeX is invalid.
    if (!self->isValidTex) {
        fs::path pdfPath = self->texTmpDir / "tex.pdf";
        std::error_code ec;
        fs::remove(pdfPath, ec);
    }

    if (self->isValidTex) {
        self->temporaryRender = self->loadRendered(self->lastPreviewedTex);
        if (self->temporaryRender != nullptr) {
            self->dlg->setTempRender(self->temporaryRender->getPdf());
        } else {
            self->isValidTex = false;
        }
    }

    self->updatingCancellable.reset();

    // The text has changed meanwhile: render that one, and report nothing as done before
    if (const string currentTex = self->dlg->getBufferContents(); currentTex != self->lastPreviewedTex) {
        self->triggerImageUpdate(currentTex);
        return;
    }

    // Must stay the last statement: an ExtEdLatexDialog with auto-confirm closes itself in here, and `self` is gone
    // with it
    self->updateStatus();
}

bool LatexController::isUpdating() { return updatingCancellable != nullptr; }

void LatexController::updateStatus() { this->dlg->setCompilationStatus(isValidTex, !isUpdating(), texProcessOutput); }

auto LatexController::loadRendered(string renderedTex) -> std::unique_ptr<TexImage> {
    if (!this->isValidTex) {
        return nullptr;
    }

    fs::path pdfPath = texTmpDir / "tex.pdf";
    auto contents = Util::readString(pdfPath, true, std::ios::binary);
    if (!contents) {
        return nullptr;
    }

    auto img = std::make_unique<TexImage>();
    GError* err{};
    bool loaded = img->loadData(std::move(*contents), &err);

    if (err != nullptr) {
        string message = FS(_F("Could not load LaTeX PDF file: {1}") % err->message);
        XojMsgBox::showErrorToUser(control->getGtkWindow(), message);
        g_error_free(err);
        return nullptr;
    } else if (!loaded || !img->getPdf()) {
        XojMsgBox::showErrorToUser(control->getGtkWindow(), FS(_F("Could not load LaTeX PDF file")));
        return nullptr;
    }

    img->setText(std::move(renderedTex));
    img->setColor(this->renderColor);

    return img;
}

void LatexController::insertTexImage() {
    xoj_assert(this->isValidTex);
    xoj_assert(this->temporaryRender != nullptr);

    Document* doc = this->control->getDocument();

    auto lock = std::shared_lock(*doc);
    Layer* layer = page->getSelectedLayer();
    XournalView* xournal = this->control->getWindow() ? this->control->getWindow()->getXournal() : nullptr;
    auto pageNr = xournal ? xournal->getCurrentPage() : npos;
    auto* view = xournal ? xournal->getViewFor(pageNr) : nullptr;

    if (!view || view->getPage() != page) {
        g_warning("Active page changed while you edited the tex code. Aborting.");
        return;
    }
    lock.unlock();

    this->control->clearSelectionEndText();
    // A changed formula takes the depth of the old one, a new one goes on top
    Element::Index depth = std::numeric_limits<Element::Index>::max();
    if (this->selectedElem) {
        const auto undo = control->getUndoRedoHandler();
        doc->lock();
        auto [orig, elementIndex] = layer->removeElement(selectedElem);
        doc->unlock();

        if (elementIndex != Element::InvalidIndex) [[likely]] {
            xoj_assert(orig.get() == this->selectedElem);
            depth = elementIndex;
            this->temporaryRender->setTransformation(this->selectedElem->getTransformation());
            if (const ShapeId origId = this->selectedElem->getBindingId(); origId != 0) {
                this->temporaryRender->setId(origId);
            }
            this->temporaryRender->setLink(this->selectedElem->getLink());
            this->temporaryRender->setExtras(this->selectedElem->getExtras());

            auto groupUndoAction = std::make_unique<GroupUndoAction>(_("Edit LaTeX"));
            auto deleteUndoAction = std::make_unique<DeleteUndoAction>(page, false);
            deleteUndoAction->addElement(layer, std::move(orig), elementIndex);
            groupUndoAction->addAction(std::move(deleteUndoAction));
            auto insertUndoAction = std::make_unique<InsertUndoAction>(page, layer, this->temporaryRender.get());
            groupUndoAction->addAction(std::move(insertUndoAction));
            undo->addUndoAction(std::move(groupUndoAction));
            page->fireElementChanged(selectedElem);
        } else {
            // Fallback as if there was no original TexImage...
            this->temporaryRender->setTransformation(xoj::util::Matrix::TRANSLATION(posx, posy));
            control->getUndoRedoHandler()->addUndoAction(
                    std::make_unique<InsertUndoAction>(page, layer, this->temporaryRender.get()));
        }
    } else {
        this->temporaryRender->setTransformation(xoj::util::Matrix::TRANSLATION(posx, posy));
        control->getUndoRedoHandler()->addUndoAction(
                std::make_unique<InsertUndoAction>(page, layer, this->temporaryRender.get()));
    }

    // Select the element
    auto selection = SelectionFactory::createFromFloatingElement(control, page, layer, view,
                                                                 std::move(this->temporaryRender), depth);
    EditSelection* sel = selection.get();
    view->getXournal()->setSelection(selection.release());
    if (sel) {
        sel->syncBindingFollowersNow();
    }
}

void LatexController::cancelEditing() {
    // The original element is currently selected. This drops it back onto the page
    this->control->clearSelectionEndText();
}


void LatexController::insertLatex(PageRef page, Control* ctrl, double x, double y) {
    auto self = std::make_unique<LatexController>(ctrl);
    auto depStatus = self->findTexDependencies();
    if (!depStatus.success) {
        XojMsgBox::showErrorToUser(ctrl->getGtkWindow(), depStatus.errorMsg);
        return;
    }

    self->page = page;
    self->renderColor = ctrl->getToolHandler()->getTool(TOOL_LATEX).getColor();
    self->renderColor.alpha = 0xff;

    // Is there already a teximage at the click location? If yes, find the most recent one.
    self->selectedElem = nullptr;
    auto lock = std::shared_lock(*self->control->getDocument());
    auto& el = page->getSelectedLayer()->getElements();
    for (auto e = el.rbegin(); e != el.rend(); ++e) {
        if ((*e)->getType() == ELEMENT_TEXIMAGE || (*e)->getType() == ELEMENT_TEXT) {
            static_assert(std::is_base_of_v<RectangularElement, TexImage> &&
                          std::is_base_of_v<RectangularElement, Text>);
            if ((*e)->hasBoundingBoxContaining(x, y)) {
                self->selectedElem = static_cast<RectangularElement*>((*e).get());
                break;
            }
        }
    }

    if (self->selectedElem) {
        xoj::util::Rectangle<double> rect = self->selectedElem->getSnappedBounds();
        self->posx = rect.x;
        self->posy = rect.y;

        if (auto* img = dynamic_cast<const TexImage*>(self->selectedElem)) {
            self->initialTex = img->getText();
            self->renderColor = img->getColor();
            self->renderColor.alpha = 0xff;
            self->temporaryRender = img->cloneTexImage();
            self->isValidTex = true;
        } else if (auto* txt = dynamic_cast<const Text*>(self->selectedElem)) {
            self->initialTex = "\\text{" + txt->getText() + "}";
        } else {
            xoj_assert(false);
        }
    } else {
        self->posx = x;
        self->posy = y;
    }
    lock.unlock();

    showTexEditDialog(std::move(self));
}

void LatexController::recolorTexImages(Control* control, PageRef page, Layer* /*layer*/, std::vector<TexImage*> targets,
                                       Color newColor, xoj::util::GObjectSPtr<GCancellable> cancellable) {
    if (!control || targets.empty()) {
        return;
    }

    const LatexSettings& settings = control->getSettings()->latexSettings;
    std::string errMsg;
    auto loadedTemplate = loadLatexTemplate(settings.globalTemplatePath, errMsg);
    if (!loadedTemplate) {
        XojMsgBox::showErrorToUser(control->getGtkWindow(), errMsg);
        return;
    }

    newColor.alpha = 0xff;
    auto job = std::make_shared<RecolorJob>(settings);
    job->alive = control->getAliveToken();
    job->control = control;
    job->page = std::move(page);
    job->targets = std::move(targets);
    job->newColor = newColor;
    job->cancellable = std::move(cancellable);
    job->latexTemplate = std::move(*loadedTemplate);

    runNextRecolorTarget(std::move(job));
}
