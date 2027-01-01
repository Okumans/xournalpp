#include "WorkRecovery.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <memory>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>

#include <glib.h>
#include <gtk/gtk.h>

#include "control/files/Autosave.h"        // for Autosave
#include "control/files/DocumentCloser.h"  // for DocumentCloser
#include "control/files/DocumentOpener.h"  // for DocumentOpener
#include "control/files/FileDialogs.h"     // for FileDialogs
#include "util/PathUtil.h"             // for getConfigFile, toDisplayName
#include "util/i18n.h"                 // for _, FS, _F
#include "util/raii/CStringWrapper.h"  // for OwnedCString

namespace {
/// Date and time as text, in the user's format
std::string toLocalTime(fs::file_time_type time) {
    // C++20 has no portable conversion between the clocks yet: go by the age
    const auto age = std::chrono::duration_cast<std::chrono::seconds>(fs::file_time_type::clock::now() - time);
    GDateTime* now = g_date_time_new_now_local();
    GDateTime* then = g_date_time_add_seconds(now, -static_cast<double>(age.count()));
    auto text = xoj::util::OwnedCString::assumeOwnership(then ? g_date_time_format(then, "%x %H:%M") : nullptr);
    if (then) {
        g_date_time_unref(then);
    }
    g_date_time_unref(now);
    return text ? text.get() : "";
}

std::string nameOf(const AutosaveRecord::Work& work) {
    return work.document.empty() ? _("Untitled document") : Util::toDisplayName(work.document.filename());
}

/// Without touching the disk for documents of other names: they may be on a drive which does not answer
bool isSameDocument(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return a == b || (!a.empty() && a.filename() == b.filename() && fs::equivalent(a, b, ec));
}

std::string questionAbout(const WorkRecovery::Leftover& leftover, const std::deque<WorkRecovery::Leftover>& others) {
    const auto& work = *leftover.record.getWork();
    std::string text = _("Xournal++ was not closed properly. There is an autosave with work which was not saved.");
    text += "\n\n" + FS(_F("Document: {1}") % nameOf(work));
    if (!work.document.empty()) {
        text += "\n" + FS(_F("Folder: {1}") % Util::toDisplayName(work.document.parent_path()));
    }
    text += "\n" + FS(_F("Autosaved: {1}") % toLocalTime(leftover.written));
    if (leftover.documentIsNewer) {
        text += "\n\n";
        text += _("The document has been saved since then. If you restore the autosave and save it, it replaces what "
                  "is in the document now.");
    }
    if (!others.empty()) {
        std::string names;
        for (const auto& other: others) {
            names += (names.empty() ? "" : ", ") + nameOf(*other.record.getWork());
        }
        text += "\n\n" + FS(_F("There is also autosaved work of: {1}. You are asked about it next, or at the next "
                               "start if you restore this one.") %
                            names);
    }
    return text;
}

/// The id of the record which belongs to the same document as the emergency save, or an empty string
std::string readEmergencySaveNote(const fs::path& recordFolder) {
    gchar* contents = nullptr;
    if (!g_file_get_contents(Util::toGFilename(AutosaveRecord::emergencySaveNote(recordFolder)).c_str(), &contents,
                             nullptr, nullptr)) {
        return "";
    }
    return xoj::util::OwnedCString::assumeOwnership(contents).get();
}
}  // namespace

std::string RestoredWork::discard(const fs::path& keep) {
    std::stringstream msg;
    for (const auto& file: this->files) {
        std::error_code error;
        if (!keep.empty() && fs::equivalent(file, keep, error)) {
            continue;
        }
        error.clear();
        if (!fs::remove(file, error) && error) {
            msg << FS(_F("Failed to delete file: {1}") % Util::toDisplayName(file)) << std::endl;
            msg << error << std::endl << error.message() << std::endl;
            msg << FS(_F("Please delete the file manually"));
        }
    }
    this->files.clear();
    if (this->record) {
        this->record->clear();
        this->record.reset();
    }
    return msg.str();
}

WorkRecovery::WorkRecovery(DocumentCloser& closer, DocumentOpener& opener, Autosave& autosave, FileDialogs& dialogs,
                           std::function<bool()> hasWindow, fs::path recordFolder):
        closer(&closer),
        opener(&opener),
        autosave(&autosave),
        dialogs(&dialogs),
        hasWindow(std::move(hasWindow)),
        recordFolder(std::move(recordFolder)) {}

void WorkRecovery::offerAll() {
    opener->runWhenIdle(aliveFlag.bind([this] { offerAllNow(); }));
}

void WorkRecovery::offerAllNow() {
    this->started = true;
    auto records = AutosaveRecord::claimLeftovers(this->recordFolder);
    const auto emergencySave = Util::getConfigFile("emergencysave.xopp");
    if (std::error_code ec; fs::exists(emergencySave, ec)) {
        offerEmergencySave(emergencySave, std::move(records));
    } else {
        offerAutosaves(std::move(records));
    }
}

void WorkRecovery::offerFor(const fs::path& document) {
    if (!this->started) {
        return;
    }
    auto records = AutosaveRecord::claimLeftovers(this->recordFolder);
    std::erase_if(records, [&](const auto& r) { return !isSameDocument(r.getWork()->document, document); });
    auto leftovers = findAutosaves(std::move(records));
    std::erase_if(leftovers, [](const Leftover& l) { return l.documentIsNewer; });
    askAboutNext(std::move(leftovers));
}

void WorkRecovery::offerEmergencySave(const fs::path& file, std::vector<AutosaveRecord> records) {
    std::string msg = _("Xournal++ crashed last time. Would you like to restore the last edited file?");

    // The crash handler wrote the emergency save after every autosave of that program: it is the newer copy
    std::optional<AutosaveRecord> olderCopy;
    if (const auto id = readEmergencySaveNote(this->recordFolder); !id.empty()) {
        auto it = std::find_if(records.begin(), records.end(), [&](const auto& r) { return r.getId() == id; });
        if (it != records.end()) {
            olderCopy = std::move(*it);
            records.erase(it);
            msg += "\n\n" + FS(_F("Document: {1}") % nameOf(*olderCopy->getWork())) + "\n\n";
            msg += _("There is also an older autosave of it, which is deleted together with this file.");
        }
    }

    enum { DELETE_FILE = 1, RESTORE_FILE };
    dialogs->ask(_("Recovery file detected"), msg, {{_("Delete file"), DELETE_FILE}, {_("Restore file"), RESTORE_FILE}},
                 aliveFlag.bind([this, file, olderCopy = std::move(olderCopy),
                                 records = std::move(records)](int response) mutable {
                     RestoredWork work{{file}, {}, std::nullopt};
                     if (response == RESTORE_FILE) {
                         if (olderCopy) {
                             work.document = olderCopy->getWork()->document;
                             work.files.push_back(olderCopy->getWork()->autosave);
                             work.record = std::move(olderCopy);
                         }
                         // std::function wants to be copied
                         auto others = std::make_shared<std::vector<AutosaveRecord>>(std::move(records));
                         restoreWork(std::move(work), [this, others](RestoredWork* failed) {
                             if (!failed) {
                                 return;
                             }
                             if (failed->record) {  // The older copy may be readable
                                 others->push_back(std::move(*failed->record));
                             }
                             offerAutosaves(std::move(*others));
                         });
                         return;
                     }
                     if (response == DELETE_FILE) {
                         if (olderCopy) {
                             work.files.push_back(olderCopy->getWork()->autosave);
                             work.record = std::move(olderCopy);
                         }
                         if (const auto error = work.discard(); !error.empty()) {
                             dialogs->showError(error);
                         }
                     }
                     olderCopy.reset();
                     offerAutosaves(std::move(records));
                 }));
}

void WorkRecovery::restoreWork(RestoredWork work, std::function<void(RestoredWork*)> callback) {
    // Shared: a std::function has to be copyable
    auto shared = std::make_shared<RestoredWork>(std::move(work));
    const auto alive = aliveFlag.token();
    if (!this->opener->cancelImport() || !alive) {
        return;
    }
    this->closer->close(aliveFlag.bind([this, shared, callback = std::move(callback)](bool closed) {
        if (!closed) {
            return;
        }
        using Outcome = DocumentOpener::Outcome;
        opener->openRestoredWork(shared->files.front(), shared->document,
                                 aliveFlag.bind([this, shared, callback](Outcome outcome) {
                                     if (outcome == Outcome::CANCELLED) {
                                         return;  // It can be read: there is no reason to ask about the next one
                                     }
                                     const bool loaded = outcome == Outcome::OPENED;
                                     if (loaded) {
                                         autosave->finishRestore(std::move(*shared));
                                     }
                                     callback(loaded ? nullptr : shared.get());
                                 }));
    }));
}

auto WorkRecovery::findAutosaves(std::vector<AutosaveRecord> records) -> std::deque<Leftover> {
    std::deque<Leftover> found;
    for (auto& record: records) {
        const auto work = *record.getWork();
        std::error_code ec;
        const auto written = fs::last_write_time(work.autosave, ec);
        if (ec) {
            // The program's own folder of autosaves is only gone if somebody deleted it
            const bool missing = ec == std::errc::no_such_file_or_directory;
            if (missing && (work.document.empty() || fs::is_directory(work.autosave.parent_path(), ec))) {
                record.clear();
            }
            continue;
        }
        const auto saved = work.document.empty() ? fs::file_time_type::min() : fs::last_write_time(work.document, ec);
        found.push_back({std::move(record), written, !ec && saved > written});
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.written > b.written; });
    return found;
}

void WorkRecovery::offerAutosaves(std::vector<AutosaveRecord> records) {
    if (records.empty()) {
        return;
    }
    // In a thread: a network drive which does not answer must not hold up the program
    std::thread([this, alive = aliveFlag.token(), records = std::move(records)]() mutable {
        alive.post([this, leftovers = findAutosaves(std::move(records))]() mutable {
            askAboutNext(std::move(leftovers));
        });
    }).detach();
}

void WorkRecovery::askAboutNext(std::deque<Leftover> leftovers) {
    // Shared: a std::function has to be copyable
    auto shared = std::make_shared<std::deque<Leftover>>(std::move(leftovers));
    opener->runWhenIdle(aliveFlag.bind([this, shared] { askAboutNextNow(std::move(*shared)); }));
}

void WorkRecovery::askAboutNextNow(std::deque<Leftover> leftovers) {
    if (leftovers.empty() || !hasWindow()) {
        return;
    }
    auto next = std::move(leftovers.front());
    leftovers.pop_front();
    const auto question = questionAbout(next, leftovers);

    enum { DISCARD = 1, RESTORE };
    dialogs->ask(_("Restore autosaved work?"), question,
                 {{_("Discard"), DISCARD}, {_("Later"), GTK_RESPONSE_CANCEL}, {_("Restore"), RESTORE}},
                 aliveFlag.bind(
                         [this, record = std::move(next.record), others = std::move(leftovers)](int response) mutable {
                             const auto work = *record.getWork();
                             RestoredWork restored{{work.autosave}, work.document, std::move(record)};
                             if (response == RESTORE) {
                                 auto rest = std::make_shared<std::deque<Leftover>>(std::move(others));
                                 restoreWork(std::move(restored), [this, rest](RestoredWork* failed) {
                                     if (failed) {
                                         askAboutNext(std::move(*rest));
                                     }
                                 });
                                 return;
                             }
                             if (response == DISCARD) {
                                 if (const auto error = restored.discard(); !error.empty()) {
                                     dialogs->showError(error);
                                 }
                             }
                             askAboutNext(std::move(others));
                         }),
                 RESTORE);
}
