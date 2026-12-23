/*
 * Xournal++
 *
 * Audio attached to an element
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <memory>   // for shared_ptr

#include "util/serializing/Serializable.h"  // for Serializable

#include "filesystem.h"  // for path

class AudioAttachment;
class ObjectInputStream;
class ObjectOutputStream;

class AudioContent: public Serializable {
public:
    AudioContent() = default;
    AudioContent(AudioContent&&) = default;
    AudioContent(const AudioContent&) = default;
    AudioContent& operator=(AudioContent&&) = default;
    AudioContent& operator=(const AudioContent&) = default;

    ~AudioContent() override = default;
    void serialize(ObjectOutputStream& out) const override;
    void readSerialized(ObjectInputStream& in) override;

    inline void setTimestamp(size_t ts) { timestamp = ts; }
    inline size_t getTimestamp() const { return timestamp; }

    /*
     * The recording is one of two things: a file of the user's audio folder (or any other path outside the notebook),
     * named by setAudioFilename(), or an attachment that belongs to the notebook, given to setAudioAttachment().
     */
    void setAudioFilename(fs::path fn);
    void setAudioAttachment(std::shared_ptr<const AudioAttachment> a);
    /// The name of the recording: the path of the file, or the name of the attachment inside the notebook
    inline auto getAudioFilename() const -> fs::path const& { return audioFilename; }
    /// nullptr unless the recording is stored in the notebook
    inline auto getAudioAttachment() const -> std::shared_ptr<const AudioAttachment> const& { return attachment; }
    /// The file to hand to the player. Empty if there is none.
    fs::path getPlaybackFile(const fs::path& audioFolder) const;

private:
    size_t timestamp = 0;  ///< Timestamp, to match it to the audio stream
    fs::path audioFilename{};
    std::shared_ptr<const AudioAttachment> attachment;
};
