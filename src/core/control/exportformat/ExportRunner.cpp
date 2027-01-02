#include "ExportRunner.h"

#include <algorithm>     // for any_of
#include <optional>      // for optional
#include <shared_mutex>  // for shared_lock
#include <system_error>  // for error_code
#include <utility>       // for move, exchange
#include <vector>        // for vector

#include <adwaita.h>

#include "control/Control.h"                      // for Control
#include "control/files/DocumentCloser.h"         // for DocumentCloser
#include "control/jobs/ExportParameters.h"        // for ExportParameters
#include "gui/MainWindow.h"                       // for MainWindow
#include "gui/WorkBar.h"                          // for WorkBar
#include "gui/XournalView.h"                      // for XournalView
#include "gui/dialog/FileChooserFiltersHelper.h"  // for FileType
#include "model/Document.h"                       // for Document
#include "util/PathUtil.h"                        // for toDisplayName
#include "util/PlaceholderString.h"               // for PlaceholderString
#include "util/XojMsgBox.h"                       // for XojMsgBox
#include "util/i18n.h"                            // for _, FS, _F

#include "BackgroundPdf.h"  // for refusalToExport, sourceAmong
#include "ExportTask.h"     // for ExportTask

namespace xoj::exporting {

namespace {
enum CloseAnswer { KEEP_OPEN = GTK_RESPONSE_CANCEL, CLOSE_WHEN_DONE = 1, CANCEL_EXPORT = 2 };

/**
 * Before an export which the user asked for writes `files`: asks first if one of them is the file the document was made
 * from, or if some are there which the file chooser did not ask about (all but `chosen`). Calls `go` when it may.
 */
void askBeforeExport(Control& control, const Document& doc, const std::vector<fs::path>& files, const fs::path& chosen,
                     xoj::util::move_only_function<void()> go) {
    // Nobody is asked about what is refused afterwards
    for (const auto& file: files) {
        if (const std::string refusal = refusalToExport(doc, file); !refusal.empty()) {
            XojMsgBox::showErrorToUser(control.getGtkWindow(), refusal);
            return;
        }
    }
    const std::optional<ExportSource> source = sourceAmong(doc, files);
    size_t others = 0;
    for (const auto& file: files) {
        std::error_code ec;
        if (file != chosen && !(source && file == source->file) && fs::exists(file, ec)) {
            ++others;
        }
    }
    if (!source && others == 0) {
        go();
        return;
    }

    std::string heading = _("Replace existing files?");
    std::string details;
    if (!source) {
        details = FS(_F("Files of this export which already exist and would be replaced: {1}") % others);
    } else {
        heading = _("Replace the original file?");
        const std::string name = Util::toDisplayName(source->file.filename());
        if (source->isOriginalPdf) {
            details = FS(_F("\"{1}\" is the original PDF which you opened. This export will replace it. The original "
                            "cannot be brought back.") %
                         name);
        } else {
            details = FS(_F("\"{1}\" is the file this notebook was made from. This export will replace it.") % name);
            if (source->readPartly) {
                details += std::string(" ") + _("What Xournal++ could not read from it will be lost.");
            }
        }
        if (others != 0) {
            details += "\n" +
                       FS(PlaceholderString(ngettext("{1} other file of this export will be replaced too.",
                                                     "{1} other files of this export will be replaced too.", others)) %
                          others);
        }
    }
    XojMsgBox::askQuestion(
            control.getGtkWindow(), heading, details,
            {{_("Cancel"), GTK_RESPONSE_CANCEL}, {_("Replace"), GTK_RESPONSE_OK, ADW_RESPONSE_DESTRUCTIVE}},
            control.getAliveToken().bind([go = std::move(go)](int response) mutable {
                if (response == GTK_RESPONSE_OK) {
                    go();
                }
            }),
            GTK_RESPONSE_CANCEL);
}
}  // namespace

ExportRunner::ExportRunner(Control& control): control(control) {
    listening = formats.listenRemoved([this](const ExportFormat& format) {
        if (running && running->parameters->format.get() == &format) {
            cancel();
        }
    });
}

ExportRunner::~ExportRunner() { close(); }

void ExportRunner::close() {
    listening.reset();
    dismissCloseQuestion();
    if (cancelClicked != 0) {
        if (MainWindow* win = control.getWindow()) {
            g_signal_handler_disconnect(win->get("btCancelExport"), std::exchange(cancelClicked, 0));
        } else {
            cancelClicked = 0;
        }
    }
    runningFiles.clear();
    if (auto task = std::exchange(running, nullptr)) {
        task->cancel();
    }
}

bool ExportRunner::isFree() {
    if (running) {
        XojMsgBox::showErrorToUser(control.getGtkWindow(),
                                   FS(_F("\"{1}\" is still being written. Export again once it is done.") %
                                      Util::toDisplayName(running->target.filename())));
    }
    return !running;
}

bool ExportRunner::isWriting(const fs::path& file) const {
    const auto plain = [](const fs::path& path) {
        // Of a file which is not there yet, its folder still tells whether a link leads to it
        std::error_code ec;
        const fs::path whole = fs::absolute(path, ec).lexically_normal();
        const fs::path folder = fs::weakly_canonical(whole.parent_path(), ec);
        return ec ? whole : folder / whole.filename();
    };
    return std::ranges::any_of(runningFiles, [&](const fs::path& target) {
        std::error_code ec;
        return plain(target) == plain(file) || (fs::equivalent(target, file, ec) && !ec);
    });
}

bool ExportRunner::canStart(const std::shared_ptr<const ExportFormat>& format) {
    if (!isFree()) {
        return false;
    }
    if (!format || formats.find(format->getId()) != format) {
        XojMsgBox::showErrorToUser(control.getGtkWindow(), FS(_F("{1} is not there any more.") %
                                                              (format ? format->getName() : _("This format"))));
        return false;
    }
    return true;
}

void ExportRunner::askAndStart(fs::path target, std::unique_ptr<ExportParameters> parameters) {
    if (!canStart(parameters->format)) {
        return;
    }
    // What is exported is what there is now, however long the question below takes to answer
    OutputSource source = control.handToOutput();
    const auto files = parameters->format->getOutputFiles(source, target, *parameters);

    const Document& doc = *source.document();  // Stays where it is when the source is moved
    auto go = [this, source = std::move(source), target, parameters = std::move(parameters)]() mutable {
        start(std::move(source), std::move(target), std::move(parameters));
    };
    askBeforeExport(control, doc, files, target, std::move(go));
}

void ExportRunner::start(OutputSource source, fs::path target, std::unique_ptr<ExportParameters> parameters) {
    const std::shared_ptr<const ExportFormat> format = parameters->format;
    if (!canStart(format)) {
        return;
    }

    const uint64_t seq = ++exportSeq;
    runningFiles = format->getOutputFiles(source, target, *parameters);
    label = FS(_F("Exporting \"{1}\"") % Util::toDisplayName(target.filename()));
    ExportTask::Listener listener;
    listener.progress = [this, alive = control.getAliveToken(), seq](std::optional<double> fraction,
                                                                     std::string detail) {
        alive.post([this, seq, fraction, detail = std::move(detail)]() { showState(seq, fraction, detail); });
    };
    listener.finished = [this, alive = control.getAliveToken()](ExportOutcome outcome, std::string error) {
        if (!alive.isAlive()) {
            return;
        }
        finished(outcome, error);
    };
    // The one in the window, which is not what is exported. It is there for longer than any job
    listener.refusal = [&control = control](const fs::path& file) {
        const Document& doc = *control.getDocument();
        std::shared_lock lock(doc);
        return refusalToExport(doc, file);
    };
    running = std::make_shared<ExportTask>(std::move(source), std::move(target), std::move(parameters),
                                           std::move(listener));

    if (WorkBar* bar = control.getWorkBar()) {
        bar->begin(WorkBar::Work::EXPORT, label, label);
    }
    if (MainWindow* win = control.getWindow()) {
        auto* button = GTK_WIDGET(win->get("btCancelExport"));
        gtk_widget_set_sensitive(button, true);
        gtk_widget_set_visible(button, true);
        cancelClicked = g_signal_connect_swapped(button, "clicked",
                                                 G_CALLBACK(+[](ExportRunner* self) { self->cancel(); }), this);
    }

    const auto task = running;  // It may end at once
    format->start(control, task);
}

void ExportRunner::cancel() {
    const auto task = running;
    if (!task) {
        return;
    }
    if (MainWindow* win = control.getWindow()) {
        // One click is enough: what can stop does so at the end of its step
        gtk_widget_set_sensitive(GTK_WIDGET(win->get("btCancelExport")), false);
        control.getWorkBar()->setText(WorkBar::Work::EXPORT, _("Cancelling…"),
                                      FS(_F("Cancelling \"{1}\"…") % Util::toDisplayName(task->target.filename())));
        win->getXournal()->requestFocus();
    }
    task->cancel();
}

void ExportRunner::showState(uint64_t seq, std::optional<double> fraction, const std::string& detail) {
    WorkBar* bar = control.getWorkBar();
    if (!running || seq != exportSeq || running->isCancelled() || !bar) {
        return;
    }
    bar->setFraction(WorkBar::Work::EXPORT, fraction);
    const std::string text = detail.empty() ? label : FS(_F("{1}: {2}") % label % detail);
    bar->setText(WorkBar::Work::EXPORT, text, text);
}

void ExportRunner::finished(ExportOutcome outcome, const std::string& error) {
    const auto done = std::exchange(running, nullptr);
    if (!done) {
        return;
    }
    const auto files = std::exchange(runningFiles, {});
    dismissCloseQuestion();
    MainWindow* win = control.getWindow();
    if (win) {
        auto* button = GTK_WIDGET(win->get("btCancelExport"));
        // The user may be typing somewhere: only the keyboard of the button, or one which is nowhere, goes to the page
        GtkWidget* focus = gtk_window_get_focus(control.getGtkWindow());
        const bool focusCanvas = !focus || focus == button;
        gtk_widget_set_visible(button, false);
        g_signal_handler_disconnect(button, std::exchange(cancelClicked, 0));
        control.getWorkBar()->end(WorkBar::Work::EXPORT);
        if (focusCanvas) {
            win->getXournal()->requestFocus();
        }
    }
    if (outcome == ExportOutcome::Done) {
        std::error_code ec;
        for (const auto& file: files) {
            if (fs::exists(file, ec)) {
                written.insert(file);
            }
        }
    }
    if (outcome == ExportOutcome::Failed && !error.empty()) {
        // The window stays for the user to read this, and to try again
        control.getDocumentCloser().cancelWaitingCloses();
        XojMsgBox::showErrorToUser(control.getGtkWindow(), error);
    } else if (outcome == ExportOutcome::Done && done->isCancelled()) {
        // Cancel arrived too late: the files were already put into place
        control.getDocumentCloser().cancelWaitingCloses();
        const std::string notice =
                files.size() > 1 ? std::string(_("The files were already written")) :
                                   FS(_F("{1} was already written") % Util::toDisplayName(done->target.filename()));
        XojMsgBox::showMessageToUser(control.getGtkWindow(), notice, GTK_MESSAGE_INFO);
    }
    if (!control.isBlocked()) {  // Else unblock() lets them go on
        control.getDocumentCloser().runWaitingCloses();
    }
}

fs::path ExportRunner::suggestTarget(const ExportParameters& parameters, fs::path file) const {
    if (!parameters.format || !parameters.format->suggestsUnusedName()) {
        return file;
    }
    file.replace_extension(parameters.format->getFileType().extension);
    const OutputSource source = OutputSource::headless(*control.getDocument());
    const auto existsForeign = [&](const fs::path& candidate) {
        std::error_code ec;
        auto outputs = parameters.format->getOutputFiles(source, candidate, parameters);
        if (outputs.empty()) {
            outputs.push_back(candidate);
        }
        for (const auto& out: outputs) {
            if (fs::exists(out, ec) && !written.contains(out)) {
                return true;
            }
        }
        return false;
    };
    const fs::path stem = file.stem();
    for (int number = 2; existsForeign(file); ++number) {
        fs::path name = stem;
        name += "-" + std::to_string(number);
        name += file.extension();
        file.replace_filename(name);
    }
    return file;
}

void ExportRunner::askAboutClose(bool allowCancel) {
    if (!running || (question && allowCancel)) {
        return;
    }
    dismissCloseQuestion();  // It may have "Keep Open"
    std::vector<XojMsgBox::Button> buttons = {{_("Close When Done"), CLOSE_WHEN_DONE},
                                              {_("Cancel Export"), CANCEL_EXPORT, ADW_RESPONSE_DESTRUCTIVE}};
    if (allowCancel) {
        buttons.insert(buttons.begin(), {_("Keep Open"), KEEP_OPEN});
    }
    const std::string heading =
            FS(_F("\"{1}\" is still being written") % Util::toDisplayName(running->target.filename()));
    char* escaped = g_markup_escape_text(heading.c_str(), -1);
    auto ignored = std::make_shared<bool>(false);
    questionIgnored = ignored;
    question = XojMsgBox::askQuestionWithMarkup(
            control.getGtkWindow(), escaped, _("The notebook can close when the file is written."), buttons,
            control.getAliveToken().bind([this, ignored = std::move(ignored)](int response) {
                if (*ignored) {
                    return;
                }
                if (response == CANCEL_EXPORT) {
                    cancel();
                } else if (response == KEEP_OPEN || response == GTK_RESPONSE_DELETE_EVENT) {
                    control.getDocumentCloser().cancelWaitingCloses();
                }
            }),
            allowCancel ? KEEP_OPEN : CLOSE_WHEN_DONE);
    g_free(escaped);
    // Gone once it is answered, or with its parent
    g_object_add_weak_pointer(G_OBJECT(question), reinterpret_cast<gpointer*>(&question));
}

void ExportRunner::dismissCloseQuestion() {
    if (GtkWindow* open = std::exchange(question, nullptr)) {
        if (auto ignored = std::exchange(questionIgnored, nullptr)) {
            *ignored = true;
        }
        g_object_remove_weak_pointer(G_OBJECT(open), reinterpret_cast<gpointer*>(&question));
        gtk_window_destroy(open);
    } else {
        questionIgnored.reset();
    }
}

}  // namespace xoj::exporting
