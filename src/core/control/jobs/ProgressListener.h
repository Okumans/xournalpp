/*
 * Xournal++
 *
 * Interface for progress state
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <string>   // for string

class ProgressListener {
public:
    virtual void setMaximumState(size_t max) = 0;
    virtual void setCurrentState(size_t state) = 0;
    /// Optional detail text (e.g. "page 2 of 3"), when the step has a name for the user
    virtual void setCurrentState(size_t state, std::string /*detail*/) { setCurrentState(state); }
    /// Asked as often as the work can stop. Then what is written is thrown away and no file is replaced
    virtual bool isCancelled() const { return false; }
    /// Called once the target files have been put into place
    virtual void markWritten() {}

    virtual ~ProgressListener(){};
};

class DummyProgressListener: public ProgressListener {
public:
    void setMaximumState(size_t max) override{};
    void setCurrentState(size_t state) override{};

    ~DummyProgressListener() override{};
};
