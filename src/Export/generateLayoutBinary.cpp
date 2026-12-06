#include "GenerateLayout.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <stdexcept>

#include "MPFont.h"
#include "digitalkhatt/layout/WholeGlyphLayout.h"

void GenerateLayout::generateLayoutBinary() {
  const QFileInfo fileInfo(QString::fromStdString(m_otlayout->font->projectFile().string()));
  const auto outputDirectory = fileInfo.path() + "/output";
  if (!QDir().mkpath(outputDirectory)) {
    throw std::runtime_error(("Could not create " + outputDirectory).toStdString());
  }
  const auto binaryPath = outputDirectory + "/" + fileInfo.completeBaseName() + "Layout.variants.bin";
  const auto bytes = digitalkhatt::wholeGlyphLayoutBinary(*m_otlayout, layoutPages);

  QJsonArray texts, baselines;
  for (size_t p = 0; p < layoutPages.pages.size(); ++p) {
    QJsonArray pageTexts, pageBaselines;
    for (size_t l = 0; l < layoutPages.pages[p].size(); ++l) {
      pageTexts.append(QString::fromStdU16String(layoutPages.originalPages[p][l]));
      pageBaselines.append(-layoutPages.pages[p][l].ystartposition);
    }
    texts.append(pageTexts);
    baselines.append(pageBaselines);
  }

  QJsonObject names;
  for (const auto& [code, name] : m_otlayout->glyphNamePerCode) {
    names.insert(QString::number(code), QString::fromStdString(name));
  }
  const auto metadata = QJsonDocument(QJsonObject{{"pages", texts}, {"baselines", baselines}, {"glyphNames", names}}).toJson();

  const auto save = [](const QString& name, const char* data, qint64 size) {
    QSaveFile file(name);
    if (!file.open(QIODevice::WriteOnly) || file.write(data, size) != size || !file.commit()) {
      throw std::runtime_error(("Could not save " + name + ": " + file.errorString()).toStdString());
    }
  };
  save(binaryPath, reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()));
  save(binaryPath + ".json", metadata.constData(), metadata.size());
}
