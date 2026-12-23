#include "LegacyXoppExportHandler.h"

#include "model/Shape.h"  // for Shape

int LegacyXoppExportHandler::fileFormatVersion() const { return 6; }

bool LegacyXoppExportHandler::allowZipContainer() const { return false; }

void LegacyXoppExportHandler::visitShape(XmlNode* layer, const Shape* s) { visitShapeAsStrokes(layer, s); }
