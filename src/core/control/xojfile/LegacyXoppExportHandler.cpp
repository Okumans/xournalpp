#include "LegacyXoppExportHandler.h"

int LegacyXoppExportHandler::fileFormatVersion() const { return 6; }

bool LegacyXoppExportHandler::allowZipContainer() const { return false; }

xoj::xojfile::FileTarget LegacyXoppExportHandler::fileTarget() const { return {.shapes = false}; }
