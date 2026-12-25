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

class Control;
class Document;

/**
 * Selected elements are off their layer and the text being typed is not drawn, and an output (print, export) reads the
 * layers only. So outputs take this instead of a Document, and it can only be had after both have been put back, or
 * where there is nothing to put back. Saving is different: it asks the ElementHolders and leaves the selection alone.
 */
class OutputSource {
public:
    OutputSource(OutputSource&&) = default;
    OutputSource& operator=(OutputSource&&) = default;

    /// For a document which no window edits, as on the command line
    static OutputSource headless(Document& doc) { return OutputSource(doc); }

    Document* document() const { return this->doc; }

private:
    friend class Control;  ///< Control::handToOutput()
    explicit OutputSource(Document& doc): doc(&doc) {}

    Document* doc;
};
