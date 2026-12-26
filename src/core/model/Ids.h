/*
 * Xournal++
 *
 * The ids of pages, layers and elements
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>  // for uint64_t

/*
 * An id names a page, a layer or an element for as long as the program runs: wherever it is moved to, and also while it
 * is deleted and may come back by undo. An address does not: what is deleted for good leaves it to something new.
 *
 * Each has its own, a copy too. An element which takes the place of another one as the same element for the user, only
 * changed, gets its id: see EditRecorder::Identity. So nothing in the document has the id of something else in it.
 *
 * They are types of their own, so that none is taken for another one, or for a ShapeId (what arrows are bound to, which
 * is in the file). These are not in the file: a notebook which is opened again has new ones.
 */

/// Another notebook has no page with the same id, not even in another process: links to pages are in the clipboard
enum class PageId : uint64_t { NONE = 0 };
enum class LayerId : uint64_t { NONE = 0 };
enum class ElementId : uint64_t { NONE = 0 };

// From any thread
PageId newPageId();
LayerId newLayerId();
ElementId newElementId();
