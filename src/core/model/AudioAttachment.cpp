#include "AudioAttachment.h"

#include <fstream>   // for ifstream, ofstream
#include <iterator>  // for istreambuf_iterator
#include <map>       // for map
#include <mutex>     // for mutex, lock_guard
#include <utility>   // for move

#include <glib.h>         // for g_file_open_tmp, g_warning
#include <glib/gstdio.h>  // for g_close

#include "util/PathUtil.h"  // for GFilename

namespace {
std::mutex filesMutex;
/// The attachment each temporary file was written from: elements pasted from the clipboard share it again
std::map<fs::path, std::weak_ptr<const AudioAttachment>> files;
}  // namespace

AudioAttachment::AudioAttachment(Private, fs::path name, std::string data):
        name(std::move(name)), data(std::move(data)) {}

auto AudioAttachment::create(fs::path name, std::string data) -> std::shared_ptr<const AudioAttachment> {
    return std::make_shared<AudioAttachment>(Private{}, std::move(name), std::move(data));
}

auto AudioAttachment::fromFile(const fs::path& name, const fs::path& file) -> std::shared_ptr<const AudioAttachment> {
    const std::lock_guard lock(filesMutex);
    if (const auto it = files.find(file); it != files.end()) {
        if (auto known = it->second.lock(); known && known->name == name) {
            return known;
        }
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return nullptr;
    }
    auto attachment = create(name, {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
    attachment->file = file;
    files[file] = attachment;
    return attachment;
}

auto AudioAttachment::getFile() const -> fs::path {
    const std::lock_guard lock(filesMutex);
    std::error_code ec;
    if (!this->file.empty() && fs::is_regular_file(this->file, ec)) {
        return this->file;
    }

    // Never written yet, or the temporary folder has been cleaned since
    gchar* tmpName = nullptr;
    const int fd = g_file_open_tmp("xournal_audio_XXXXXX.tmp", &tmpName, nullptr);
    if (fd == -1) {
        g_warning("Unable to create temporary file for audio attachment");
        return {};
    }
    g_close(fd, nullptr);
    const fs::path path = Util::GFilename(tmpName).toPath().value_or(fs::path{});
    g_free(tmpName);

    std::ofstream out(path, std::ios::binary);
    out.write(this->data.data(), static_cast<std::streamsize>(this->data.size()));
    out.close();
    if (!out) {
        g_warning("Unable to write temporary file for audio attachment");
        fs::remove(path, ec);
        return {};
    }
    this->file = path;
    files[path] = weak_from_this();
    return path;
}
