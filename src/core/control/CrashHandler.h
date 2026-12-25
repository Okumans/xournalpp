/*
 * Xournal++
 *
 * Error handler, prints a stacktrace if Xournal++ crashes
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string_view>

class Document;
void setEmergencyDocument(const Document* doc);
/**
 * The id of the autosave record of the document, or an empty string. An emergency save notes it, so that the next start
 * does not ask twice for the same work.
 */
void setEmergencyRecord(std::string_view id);
void installCrashHandlers();
void emergencySave();
