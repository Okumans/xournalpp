/*
 * Xournal++
 *
 * The formats which Xournal++ can open without plugins
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>

class DocumentReplacer;
class FileDialogs;
class MissingPdfQuestion;
class Settings;

namespace xoj::importing {
class ImportFormatRegistry;
class NotebookImport;

/// @return the one for notebooks, which also restores them after a crash. All arguments have to outlive the formats
std::shared_ptr<NotebookImport> addBuiltinImports(ImportFormatRegistry& registry, const Settings& settings,
                                                  const DocumentReplacer& documents,
                                                  MissingPdfQuestion& missingPdfQuestion, FileDialogs& dialogs);

}  // namespace xoj::importing
