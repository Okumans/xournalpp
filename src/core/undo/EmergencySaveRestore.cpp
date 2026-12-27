#include "EmergencySaveRestore.h"

#include "undo/UndoAction.h"  // for UndoAction
#include "util/i18n.h"        // for _

EmergencySaveRestore::EmergencySaveRestore(): UndoAction("EmergencySaveRestore") {}

EmergencySaveRestore::~EmergencySaveRestore() = default;

auto EmergencySaveRestore::repeat(const DocumentWrite&) -> bool {
    // Does nothing, only used to mark the document as changed
    return true;
}

auto EmergencySaveRestore::takeBack(const DocumentWrite&) -> bool {
    // Does nothing, only used to mark the document as changed
    return true;
}

void EmergencySaveRestore::tell(Control*) {}

auto EmergencySaveRestore::getText() -> std::string { return _("Emergency saved document"); }
