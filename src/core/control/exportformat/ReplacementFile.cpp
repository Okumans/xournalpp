#include "ReplacementFile.h"

#include <utility>  // for move

namespace xoj::exporting {

ReplacementFile::ReplacementFile(fs::path targetPath): target(std::move(targetPath)) {
    errorMessage = set.add(target);
    if (errorMessage.empty()) {
        file = set.lastPath();
    }
}

std::string ReplacementFile::commit() {
    if (!errorMessage.empty() || isTarget()) {
        return errorMessage;
    }
    errorMessage = set.commit();
    file.clear();  // Moved or removed
    return errorMessage;
}

}  // namespace xoj::exporting
