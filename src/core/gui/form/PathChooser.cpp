#include "PathChooser.h"

#include <utility>  // for move, exchange

#include "gui/dialog/FileChooserFiltersHelper.h"  // for addFilterAllFiles
#include "util/GtkUtil.h"                         // for keepClosedChoosersUntilReported
#include "util/PathUtil.h"                        // for fromGFile, toGFile
#include "util/raii/GLibGuards.h"                 // for GErrorGuard
#include "util/raii/GObjectSPtr.h"                // for GObjectSPtr

namespace xoj::form {

namespace {
/**
 * How old a chooser must be before it is cancelled. If the desktop shows it (the portal), GTK dereferences NULL when it
 * is cancelled before the desktop has confirmed the request, which takes some milliseconds.
 */
constexpr gint64 YOUNG_US = G_USEC_PER_SEC;
}  // namespace

struct PathChooser::Asking {
    std::function<void(fs::path)> answer;  ///< Empty if nobody waits any more
    PathMode mode = PathMode::OPEN;
    xoj::util::GObjectSPtr<GCancellable> cancellable{g_cancellable_new(), xoj::util::adopt};
    gint64 since = g_get_monotonic_time();
    bool over = false;
};

void PathChooser::ask(GtkWindow* parent, const Question& question, std::function<void(fs::path)> answer) {
    if (asking && !asking->over) {
        return;
    }
    xoj::util::gtk::keepClosedChoosersUntilReported();
    asking = std::make_shared<Asking>();
    asking->answer = std::move(answer);
    asking->mode = question.mode;

    xoj::util::GObjectSPtr<GtkFileDialog> dialog(gtk_file_dialog_new(), xoj::util::adopt);
    gtk_file_dialog_set_title(dialog.get(), question.title.c_str());
    if (question.current.is_absolute()) {
        const auto file = Util::toGFile(question.current);
        if (question.mode == PathMode::FOLDER) {
            gtk_file_dialog_set_initial_folder(dialog.get(), file.get());
        } else {
            gtk_file_dialog_set_initial_file(dialog.get(), file.get());
        }
    }
    if (!question.patterns.empty()) {
        xoj::util::GObjectSPtr<GListStore> filters(g_list_store_new(GTK_TYPE_FILE_FILTER), xoj::util::adopt);
        xoj::util::GObjectSPtr<GtkFileFilter> filter(gtk_file_filter_new(), xoj::util::adopt);
        std::string name;
        for (const std::string& pattern: question.patterns) {
            name += (name.empty() ? "" : ", ") + pattern;
            const bool isSuffix = pattern.starts_with("*.") && pattern.find_first_of("*?[\\", 1) == std::string::npos;
            if (isSuffix) {
                gtk_file_filter_add_suffix(filter.get(), pattern.c_str() + 2);  // Also finds "A.PNG"
            } else {
                gtk_file_filter_add_pattern(filter.get(), pattern.c_str());
            }
        }
        gtk_file_filter_set_name(filter.get(), name.c_str());
        g_list_store_append(filters.get(), filter.get());
        xoj::addFilterAllFiles(filters.get());
        gtk_file_dialog_set_filters(dialog.get(), G_LIST_MODEL(filters.get()));
        gtk_file_dialog_set_default_filter(dialog.get(), filter.get());
    }

    // GTK may answer after this object is gone
    auto* data = new std::shared_ptr<Asking>(asking);
    const auto done = +[](GObject* source, GAsyncResult* result, gpointer d) {
        const std::unique_ptr<std::shared_ptr<Asking>> own(static_cast<std::shared_ptr<Asking>*>(d));
        Asking& asking = **own;
        auto* dialog = GTK_FILE_DIALOG(source);
        const auto finish = asking.mode == PathMode::OPEN ? gtk_file_dialog_open_finish :
                            asking.mode == PathMode::SAVE ? gtk_file_dialog_save_finish :
                                                            gtk_file_dialog_select_folder_finish;
        xoj::util::GErrorGuard error{};
        const xoj::util::GObjectSPtr<GFile> file(finish(dialog, result, xoj::util::out_ptr(error)), xoj::util::adopt);
        asking.over = true;
        const auto answer = std::exchange(asking.answer, {});
        if (!file) {
            if (error && !g_error_matches(error.get(), GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
                !g_error_matches(error.get(), GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_CANCELLED) &&
                !g_error_matches(error.get(), G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
                g_warning("Choosing a file failed: %s", error->message);
            }
        } else if (answer) {
            answer(g_file_peek_path(file.get()) ? Util::fromGFile(file.get()) : fs::path());
        }
    };
    const auto start = question.mode == PathMode::OPEN ? gtk_file_dialog_open :
                       question.mode == PathMode::SAVE ? gtk_file_dialog_save :
                                                         gtk_file_dialog_select_folder;
    start(dialog.get(), parent, asking->cancellable.get(), done, data);
}

bool PathChooser::isAsking() const { return asking && !asking->over; }

void PathChooser::close() {
    const auto old = std::exchange(asking, nullptr);
    if (!old || old->over) {
        return;
    }
    old->answer = {};
    const gint64 age = g_get_monotonic_time() - old->since;
    if (age >= YOUNG_US) {
        g_cancellable_cancel(old->cancellable.get());
        return;
    }
    g_timeout_add_full(
            G_PRIORITY_DEFAULT, static_cast<guint>((YOUNG_US - age) / 1000 + 1),
            +[](gpointer d) -> gboolean {
                const auto& waiting = *static_cast<std::shared_ptr<Asking>*>(d);
                if (!waiting->over) {
                    g_cancellable_cancel(waiting->cancellable.get());
                }
                return G_SOURCE_REMOVE;
            },
            new std::shared_ptr<Asking>(old), +[](gpointer d) { delete static_cast<std::shared_ptr<Asking>*>(d); });
}

}  // namespace xoj::form
