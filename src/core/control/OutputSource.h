/*
 * Xournal++
 *
 * The document, as it may be handed to an output
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>   // for unique_ptr
#include <utility>  // for move

#include "model/Document.h"  // for Document

class Control;

/**
 * What an output (print, export) reads. Outputs take this instead of a Document for two reasons:
 *
 * Selected elements are off their layer and the text being typed is not drawn, and an output reads the layers only: so
 * it can only be had after both have been put back, or where there is nothing to put back.
 *
 * The user goes on working while an output is written: so the source of a window's document is a copy, the state at the
 * moment it was asked for. Document::copyForOutput() says what the two share. Saving is different: it asks the
 * ElementHolders, leaves the selection alone and builds the whole file at once.
 */
class OutputSource {
public:
    OutputSource(OutputSource&&) = default;
    OutputSource& operator=(OutputSource&&) = default;

    /// For a document which nothing edits, as on the command line. It is read directly
    static OutputSource headless(Document& doc) { return OutputSource(doc); }

    /// Lives as long as this source
    Document* document() const { return this->doc; }

private:
    friend class Control;  ///< Control::handToOutput()
    explicit OutputSource(Document& doc): doc(&doc) {}
    explicit OutputSource(std::unique_ptr<Document> copy): copy(std::move(copy)), doc(this->copy.get()) {}

    std::unique_ptr<Document> copy;
    Document* doc;
};
