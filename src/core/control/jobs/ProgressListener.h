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

class ProgressListener {
public:
    virtual void setMaximumState(size_t max) = 0;
    virtual void setCurrentState(size_t state) = 0;
    /// Asked as often as the work can stop. Then what is written is thrown away and no file is replaced
    virtual bool isCancelled() const { return false; }

    virtual ~ProgressListener(){};
};

class DummyProgressListener: public ProgressListener {
public:
    void setMaximumState(size_t max) override{};
    void setCurrentState(size_t state) override{};

    ~DummyProgressListener() override{};
};
