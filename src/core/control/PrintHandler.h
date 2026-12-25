/*
 * Xournal++
 *
 * Prints a document
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <vector>      // for vector

#include <gtk/gtk.h>  // for GtkWindow, GtkPrintSettings

#include "filesystem.h"  // for path

class Document;
class GladeSearchpath;
class OutputSource;
class Settings;

namespace PrintHandler {
class PrintSession {
public:
    virtual ~PrintSession() = default;
    virtual void cancel() = 0;
    [[nodiscard]] virtual bool isActive() const = 0;
};

/**
 * Shows the print dialog, and prints once the user confirms
 * @param currentPage 0-based
 * @param selectedPages The pages chosen when the dialog opens (0-based). All pages if empty.
 */
std::unique_ptr<PrintSession> print(const OutputSource& source, GladeSearchpath* gladeSearchPath, Settings* settings,
                                    size_t currentPage, const std::vector<size_t>& selectedPages, GtkWindow* parent,
                                    std::function<void()> onFinished = {});

bool savePrintSettingsAtomically(GtkPrintSettings* settings, const fs::path& targetPath);
}  // namespace PrintHandler
