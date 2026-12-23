#include "AudioContent.h"

#include <utility>  // for move

#include <glib.h>  // for g_warning

#include "model/AudioAttachment.h"                // for AudioAttachment
#include "util/StringUtils.h"                     // for char_cast
#include "util/serializing/ObjectInputStream.h"   // for ObjectInputStream
#include "util/serializing/ObjectOutputStream.h"  // for ObjectOutputStream
#include "util/utf8_view.h"

void AudioContent::setAudioFilename(fs::path fn) {
    this->audioFilename = std::move(fn);
    this->attachment.reset();
}

void AudioContent::setAudioAttachment(std::shared_ptr<const AudioAttachment> a) {
    this->audioFilename = a->getName();
    this->attachment = std::move(a);
}

auto AudioContent::getPlaybackFile(const fs::path& audioFolder) const -> fs::path {
    if (this->attachment) {
        return this->attachment->getFile();
    }
    const fs::path& fn = this->audioFilename;
    std::error_code ec;
    if (!fn.empty() && (!fn.has_parent_path() || fs::weakly_canonical(fn.parent_path(), ec) == "/")) {
        return audioFolder / fn;  // Assume it exists
    }
    return fn;
}

void AudioContent::serialize(ObjectOutputStream& out) const {
    out.writeObject("AudioContent");

    out.writeString(char_cast(this->audioFilename.u8string()));
    out.writeSizeT(this->timestamp);
    // For the clipboard: an attachment travels as its temporary copy
    const fs::path copy = this->attachment ? this->attachment->getFile() : fs::path{};
    out.writeString(char_cast(copy.u8string()));

    out.endObject();
}

void AudioContent::readSerialized(ObjectInputStream& in) {
    in.readObject("AudioContent");

    this->audioFilename = fs::path(xoj::util::utf8(in.readString()));
    this->timestamp = in.readSizeT();
    this->attachment.reset();
    if (const auto copy = fs::path(xoj::util::utf8(in.readString())); !copy.empty()) {
        this->attachment = AudioAttachment::fromFile(this->audioFilename, copy);
        if (!this->attachment) {
            g_warning("Could not read the audio attachment %s", char_cast(this->audioFilename.u8string().c_str()));
        }
    }

    in.endObject();
}
