#include "AutosaveRecord.h"

#include <memory>
#include <system_error>
#include <utility>

#include <glib.h>

#include "util/PathUtil.h"             // for toUri, fromUri, toGFilename
#include "util/raii/CStringWrapper.h"  // for OwnedCString
#include "util/raii/GLibGuards.h"      // for GErrorGuard

namespace {
constexpr auto GROUP = "Autosave";
constexpr auto KEY_AUTOSAVE = "file";
constexpr auto KEY_DOCUMENT = "document";
constexpr auto RECORD_EXTENSION = ".ini";
constexpr auto LOCK_EXTENSION = ".lock";

using KeyFile = std::unique_ptr<GKeyFile, decltype(&g_key_file_unref)>;

/// Paths are stored as URIs: a name need not be valid UTF-8, a key file has to
std::optional<fs::path> readPath(GKeyFile* keys, const char* key) {
    auto uri = xoj::util::OwnedCString::assumeOwnership(g_key_file_get_string(keys, GROUP, key, nullptr));
    return uri ? Util::fromUri(uri.get()) : std::nullopt;
}

std::optional<AutosaveRecord::Work> readWork(const fs::path& file) {
    KeyFile keys(g_key_file_new(), g_key_file_unref);
    if (!g_key_file_load_from_file(keys.get(), Util::toGFilename(file).c_str(), G_KEY_FILE_NONE, nullptr)) {
        return std::nullopt;
    }
    auto autosave = readPath(keys.get(), KEY_AUTOSAVE);
    if (!autosave || autosave->empty()) {
        return std::nullopt;
    }
    auto document = readPath(keys.get(), KEY_DOCUMENT);
    if (!document && g_key_file_has_key(keys.get(), GROUP, KEY_DOCUMENT, nullptr)) {
        return std::nullopt;
    }
    return AutosaveRecord::Work{std::move(*autosave), document.value_or(fs::path())};
}
}  // namespace

AutosaveRecord::AutosaveRecord(fs::path folder): folder(std::move(folder)) {}

auto AutosaveRecord::file() const -> fs::path { return this->folder / (this->id + RECORD_EXTENSION); }

auto AutosaveRecord::emergencySaveNote(const fs::path& folder) -> fs::path { return folder / "emergencysave"; }

auto AutosaveRecord::claimLeftovers(const fs::path& folder) -> std::vector<AutosaveRecord> {
    std::vector<fs::path> files;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() == RECORD_EXTENSION) {
            files.push_back(it->path());
        }
    }

    std::vector<AutosaveRecord> leftovers;
    for (const auto& file: files) {
        AutosaveRecord record(folder);
        record.id = file.stem().string();
        record.lock = FileLock::tryAcquire(folder / (record.id + LOCK_EXTENSION));
        if (!record.lock) {
            continue;  // Its program is running, or another one is asking about it
        }
        if (!fs::exists(file, ec)) {
            std::move(*record.lock).remove();  // Its program has ended normally in the meantime
            continue;
        }
        record.work = readWork(file);
        if (!record.work) {
            g_warning("The autosave record %s is damaged", char_cast(file.u8string().c_str()));
            continue;
        }
        leftovers.push_back(std::move(record));
    }
    return leftovers;
}

bool AutosaveRecord::write(Work newWork) {
    this->work = std::move(newWork);

    // Always a new id: a file which another program may be about to delete is not used again
    const bool isNew = !this->lock;
    if (isNew) {
        const std::string newId = xoj::util::OwnedCString::assumeOwnership(g_uuid_string_random()).get();
        this->lock = FileLock::tryAcquire(this->folder / (newId + LOCK_EXTENSION));
        if (!this->lock) {
            g_warning("Could not lock a file in %s: the autosave will not be found after a crash",
                      char_cast(this->folder.u8string().c_str()));
            return false;
        }
        this->id = newId;
    }

    KeyFile keys(g_key_file_new(), g_key_file_unref);
    const auto autosave = Util::toUri(this->work->autosave);
    const auto document = this->work->document.empty() ? std::nullopt : Util::toUri(this->work->document);
    bool ok = autosave && (document || this->work->document.empty());
    if (ok) {
        g_key_file_set_string(keys.get(), GROUP, KEY_AUTOSAVE, autosave->c_str());
        if (document) {
            g_key_file_set_string(keys.get(), GROUP, KEY_DOCUMENT, document->c_str());
        }
        gsize length = 0;
        auto data = xoj::util::OwnedCString::assumeOwnership(g_key_file_to_data(keys.get(), &length, nullptr));
        xoj::util::GErrorGuard error{};
        ok = g_file_set_contents_full(
                Util::toGFilename(file()).c_str(), data.get(), static_cast<gssize>(length),
                GFileSetContentsFlags(G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE), 0600,
                xoj::util::out_ptr(error));
        if (!ok) {
            g_warning("Could not write an autosave record: %s", error ? error->message : "");
        }
    }
    if (!ok) {
        // What is recorded is not true anymore, or was never written
        std::error_code ec;
        fs::remove(file(), ec);
        std::move(*this->lock).remove();
        this->lock.reset();
        this->id.clear();
    }
    return ok;
}

void AutosaveRecord::clear() {
    if (this->lock) {
        // In this order: without its lock, the record would look like one that was left behind
        std::error_code ec;
        fs::remove(file(), ec);
        if (ec) {
            g_warning("Could not delete an autosave record: %s", ec.message().c_str());
        }
        std::move(*this->lock).remove();
        this->lock.reset();
        this->id.clear();
    }
    this->work.reset();
}
