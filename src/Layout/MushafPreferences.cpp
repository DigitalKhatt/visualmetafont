#include "MushafPreferences.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QFileInfo>
#include <QSettings>

#include <cmath>
#include <stdexcept>
#include <utility>

namespace {
QString fontKey(const QString& fontFile) {
  const QFileInfo file(fontFile);
  const auto canonical = file.canonicalFilePath();
  const auto path = canonical.isEmpty() ? file.absoluteFilePath() : canonical;
  const auto hash = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256);
  return QString::fromLatin1(hash.toHex());
}

std::string_view jsonView(const QByteArray& bytes) {
  return {bytes.constData(), static_cast<size_t>(bytes.size())};
}

void validateRun(const digitalkhatt::MushafRunOptions& run) {
  if (run.pageLayout) {
    auto layout = *run.pageLayout;
    layout.matchBottomMarginToHeight();
    layout.matchPaperAspectRatio();
    layout.validate();
  }
  if (!std::isfinite(run.emScale) || run.emScale < 0.01 || run.emScale > 5)
    throw std::invalid_argument("Invalid font scale");
  digitalkhatt::parseJustifier(run.justifier);
  digitalkhatt::parseStyle(run.style);
  digitalkhatt::parseShrink(run.shrink);
}
}

MushafPreferences loadMushafPreferences(const QString& fontFile) {
  MushafPreferences preferences;
  if (fontFile.isEmpty()) return preferences;
  const auto id = fontKey(fontFile);
  QSettings settings;
  const auto saved = settings.value("Mushaf/Fonts/" + id).toMap();
  const auto json = saved.value("run").toByteArray();
  try {
    digitalkhatt::layout::LegacySearchPadding legacy;
    if (!json.isEmpty()) {
      auto run = preferences.run;
      digitalkhatt::readPortableSettings(run, jsonView(json), legacy);
      digitalkhatt::finalizeSolverSettings(run);
      preferences.legacyShrink = saved.value("legacyShrink", QString::fromStdString(run.shrink)).toString();
      preferences.stretchPolicy = saved.value("stretchPolicy", QString::fromStdString(run.stretchPolicy)).toString();
      preferences.shrinkPolicy = saved.value("shrinkPolicy", QString::fromStdString(run.shrinkPolicy)).toString();
      const auto previousEngine = run.justifier;
      const bool migrated = digitalkhatt::migrateLegacyJustifier(run);
      digitalkhatt::migrateSavedFitting(run);
      validateRun(run);
      preferences.run = std::move(run);
      preferences.solverPanel = saved.value("solverPanel").toMap();
      preferences.pageFittingByEngine = saved.value("pageFittingByEngine").toMap();
      if (preferences.shrinkPolicy == "scale" || preferences.shrinkPolicy == "sclx")
        preferences.shrinkPolicy = "none";
      if (preferences.pageFittingByEngine.value("decl-policy").toString() == "sclx")
        preferences.pageFittingByEngine.insert("decl-policy", "xscale");
      if (migrated) {
        // The previous declarative combo values were inactive for a legacy run.
        preferences.stretchPolicy = QString::fromStdString(preferences.run.stretchPolicy);
        preferences.shrinkPolicy = QString::fromStdString(preferences.run.shrinkPolicy);
        preferences.pageFittingByEngine.insert("decl-policy", QString::fromStdString(preferences.run.style));
        qInfo() << "Using declarative justification for saved" << QString::fromStdString(previousEngine)
                << "settings in" << fontFile;
      }
      preferences.collisionDetection = saved.value("collisionDetection").toBool();
      preferences.texPreview = saved.value("texPreview").toBool();
    } else {
      // Read the earlier per-font solver entry without writing preferences.
      const auto solver = settings.value("SolverTuning/Fonts/" + id).toMap();
      const auto oldJson = solver.value("parameters").toByteArray();
      if (!oldJson.isEmpty()) {
        auto params = preferences.run.xpbd;
        digitalkhatt::readPortableSettings(params, jsonView(oldJson), legacy);
        digitalkhatt::layout::validateOptParams(params);
        preferences.run.report = params.toggles.reportViolations;
        preferences.run.xpbd = std::move(params);
        preferences.solverPanel = solver;
        preferences.solverPanel.remove("parameters");
      }
    }
  } catch (const std::exception& error) {
    qWarning() << "Cannot load Mushaf settings for" << fontFile << error.what();
  }
  return preferences;
}

void saveMushafPreferences(const QString& fontFile, const MushafPreferences& preferences) {
  if (fontFile.isEmpty()) throw std::invalid_argument("The font has no project file");
  validateRun(preferences.run);
  const auto json = digitalkhatt::writePortableSettings(preferences.run);
  QSettings settings;
  settings.setValue("Mushaf/Fonts/" + fontKey(fontFile), QVariantMap{
      {"run", QByteArray::fromStdString(json)},
      {"solverPanel", preferences.solverPanel},
      {"pageFittingByEngine", preferences.pageFittingByEngine},
      {"legacyShrink", preferences.legacyShrink},
      {"stretchPolicy", preferences.stretchPolicy},
      {"shrinkPolicy", preferences.shrinkPolicy},
      {"collisionDetection", preferences.collisionDetection},
      {"texPreview", preferences.texPreview}});
  settings.sync();
  if (settings.status() != QSettings::NoError)
    throw std::runtime_error("Cannot write " + settings.fileName().toStdString());
}
