/*
 * Xournal++
 *
 * The exclusive lock of a document, as an object
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <mutex>  // for unique_lock

class Document;

/**
 * Whoever holds one may change this document. The functions which change what is on a layer, a page or in the list of
 * pages ask for it, so a change without the lock does not compile.
 *
 * The lock is not recursive: whoever has the object hands it on, and does not make a second one. Whoever has locked the
 * document for reading lets go of it first. Debug builds stop at the second one, at a reader who wants to write, and at
 * the object of another document.
 *
 * While it lives, other threads which draw or save wait. So it lives in a small block: tell no listener and call no
 * function of GTK in there.
 *
 * It does not guard changes inside an element (Stroke::setWidth() and so on). They need the lock as well.
 *
 * A page or layer which is in no document yet (new, copied, taken off) belongs to whoever has made it. Its constructor
 * takes what it starts with. Changed later, it takes the object of any document: there is nobody to keep out, but also
 * nothing which says so to the compiler.
 */
class DocumentWrite {
public:
    /// Waits for the lock. The destructor gives it back
    explicit DocumentWrite(Document& doc);
    ~DocumentWrite();
    DocumentWrite(DocumentWrite&& other) noexcept;
    DocumentWrite& operator=(DocumentWrite&& other) noexcept;
    DocumentWrite(const DocumentWrite&) = delete;
    DocumentWrite& operator=(const DocumentWrite&) = delete;

    /// Locks nothing, for a document which only this thread knows: while it is loaded or made. Never for the one in the
    /// window: debug builds stop there
    static DocumentWrite unshared(Document& doc);

    Document& getDocument() const;

    /// Whether it allows a change of something in this document. nullptr is something which is in none
    bool covers(const Document* doc) const;

private:
    DocumentWrite(Document& doc, std::unique_lock<Document> lock);

    Document* doc;                    ///< nullptr after a move
    std::unique_lock<Document> lock;  ///< empty for an unshared document
};
