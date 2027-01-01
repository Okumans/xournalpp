#include "ExportRunner.h"

#include <algorithm>     // for clamp
#include <optional>      // for optional
#include <system_error>  // for error_code
#include <utility>       // for move, exchange

#include <adwaita.h>

#include "control/Control.h"                      // for Control
#include "control/files/DocumentCloser.h"         // for DocumentCloser
#include "control/jobs/ExportParameters.h"        // for ExportParameters
#include "gui/MainWindow.h"                       // for MainWindow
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
enum CloseAnswer { KEEP_WAITING = 1, CANCEL_EXPORT };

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

ExportRunner::~ExportRunner() {
    dismissCloseQuestion();
    if (cancelClicked != 0) {
        if (MainWindow* win = control.getWindow()) {
            g_signal_handler_disconnect(win->get("btCancelExport"), std::exchange(cancelClicked, 0));
        }
    }
}

bool ExportRunner::canStart(const std::shared_ptr<const ExportFormat>& format) {
    if (running) {
        XojMsgBox::showErrorToUser(control.getGtkWindow(),
                                   FS(_F("\"{1}\" is still being written. Export again once it is done.") %
                                      Util::toDisplayName(running->target.filename())));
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
    const bool countsPages = format->getCapabilities().pageRanges;
    const auto files = format->getOutputFiles(source, target, *parameters);
    label = FS(_F("Exporting \"{1}\"") % Util::toDisplayName(target.filename()));
    ExportTask::Listener listener;
    listener.progress = [this, alive = control.getAliveToken(), seq, countsPages](size_t state, size_t maximum) {
        alive.post([this, seq, state, maximum = countsPages ? maximum : 0, all = maximum]() {
            showState(seq, state, maximum ? maximum : all);
        });
    };
    listener.finished = [this, files](std::string error) {
        if (error.empty() && running && !running->isCancelled()) {
            std::error_code ec;
            for (const auto& file: files) {
                if (fs::exists(file, ec)) {
                    written.insert(file);
                }
            }
        }
        finished(error);
    };
    running = std::make_shared<ExportTask>(std::move(source), std::move(target), std::move(parameters),
                                           std::move(listener));

    control.block(label);
    if (MainWindow* win = control.getWindow()) {
        auto* button = GTK_WIDGET(win->get("btCancelExport"));
        gtk_widget_set_sensitive(button, true);
        gtk_widget_set_visible(button, true);
        cancelClicked = g_signal_connect_swapped(button, "clicked",
                                                 G_CALLBACK(+[](ExportRunner* self) { self->cancel(); }), this);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(win->get("pgState")), 0);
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
    }
    task->cancel();
}

void ExportRunner::showState(uint64_t seq, size_t state, size_t maximum) {
    MainWindow* win = control.getWindow();
    if (!running || seq != exportSeq || !win || maximum == 0) {
        return;
    }
    const double fraction = std::clamp(static_cast<double>(state) / static_cast<double>(maximum), 0.0, 1.0);
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(win->get("pgState")), fraction);
    // A format which counts pages says which one it is at
    if (running->parameters->format->getCapabilities().pageRanges) {
        gtk_label_set_text(GTK_LABEL(win->get("lbState")),
                           FS(_F("{1}: page {2} of {3}") % label % state % maximum).c_str());
    }
}

void ExportRunner::finished(const std::string& error) {
    const auto done = std::exchange(running, nullptr);
    if (!done) {
        return;
    }
    dismissCloseQuestion();
    MainWindow* win = control.getWindow();
    if (win) {
        auto* button = GTK_WIDGET(win->get("btCancelExport"));
        gtk_widget_set_visible(button, false);
        g_signal_handler_disconnect(button, std::exchange(cancelClicked, 0));
    }
    if (!error.empty()) {
        // The window stays for the user to read this, and to try again
        control.getDocumentCloser().cancelWaitingCloses();
        XojMsgBox::showErrorToUser(control.getGtkWindow(), error);
    }
    control.unblock(label);
    if (win) {
        win->getXournal()->requestFocus();
    }
}

fs::path ExportRunner::suggestTarget(const ExportFormat& format, fs::path file) const {
    if (!format.suggestsUnusedName()) {
        return file;
    }
    file.replace_extension(format.getFileType().extension);
    const fs::path stem = file.stem();
    std::error_code ec;
    for (int number = 2; fs::exists(file, ec) && !written.contains(file); ++number) {
        fs::path name = stem;
        name += "-" + std::to_string(number);
        name += file.extension();
        file.replace_filename(name);
    }
    return file;
}

void ExportRunner::askAboutClose() {
    if (!running || question) {
        return;
    }
    const std::string heading =
            FS(_F("\"{1}\" is still being written") % Util::toDisplayName(running->target.filename()));
    char* escaped = g_markup_escape_text(heading.c_str(), -1);
    question = XojMsgBox::askQuestionWithMarkup(
            control.getGtkWindow(), escaped, _("If you wait, the notebook is closed once the file is written."),
            {{_("Cancel Export"), CANCEL_EXPORT, ADW_RESPONSE_DESTRUCTIVE}, {_("Keep Waiting"), KEEP_WAITING}},
            control.getAliveToken().bind([this](int response) {
                if (response == CANCEL_EXPORT) {
                    cancel();
                }
            }),
            KEEP_WAITING);
    g_free(escaped);
    // Gone once it is answered, or with its parent
    g_object_add_weak_pointer(G_OBJECT(question), reinterpret_cast<gpointer*>(&question));
}

void ExportRunner::dismissCloseQuestion() {
    if (GtkWindow* open = std::exchange(question, nullptr)) {
        g_object_remove_weak_pointer(G_OBJECT(open), reinterpret_cast<gpointer*>(&question));
        gtk_window_destroy(open);
    }
}

}  // namespace xoj::exporting
