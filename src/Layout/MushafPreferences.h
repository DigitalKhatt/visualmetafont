#pragma once

#include <QVariantMap>

#include "Layout/MushafRunOptions.h"

struct MushafPreferences {
  digitalkhatt::MushafRunOptions run;
  QVariantMap solverPanel;
  QVariantMap pageFittingByEngine;
  QString legacyShrink;
  QString stretchPolicy;
  QString shrinkPolicy;
  bool collisionDetection = false;
  bool texPreview = false;
};

MushafPreferences loadMushafPreferences(const QString& fontFile);
void saveMushafPreferences(const QString& fontFile, const MushafPreferences& preferences);
