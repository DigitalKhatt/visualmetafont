#include "font.hpp"
#include "glyph.hpp"

#include <QDir>
#include <QFile>
#include <QSet>
#include <QSignalBlocker>
#include <QTemporaryDir>

namespace {
const auto entries = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;

bool copyTree(const QDir& from, const QDir& to, const QString& destination,
              QSet<QString>& ancestors, QString& error) {
  const auto current = from.canonicalPath();
  if (ancestors.contains(current) || !from.isReadable()) {
    error = QObject::tr("Cannot copy directory %1.").arg(from.path());
    return false;
  }
  ancestors.insert(current);
  for (const auto& item : from.entryInfoList(entries)) {
    const auto name = item.fileName();
    if (name == ".git" || name == ".DS_Store") continue;
    const auto path = to.filePath(name);
    if (item.isDir()) {
      if (item.canonicalFilePath() == destination) continue;
      if (!to.mkdir(name)) { error = QObject::tr("Cannot create %1.").arg(path); return false; }
      if (!copyTree(QDir(item.absoluteFilePath()), QDir(path), destination, ancestors, error)) return false;
    } else {
      QFile file(item.absoluteFilePath());
      if (!item.isFile() || !file.copy(path)) {
        error = QObject::tr("Cannot copy %1. %2").arg(file.fileName(), file.errorString());
        return false;
      }
    }
  }
  ancestors.remove(current);
  return true;
}

bool publishCopy(const QDir& staged, const QDir& destination, QString& error) {
  const auto names = staged.entryList(entries);
  for (const auto& name : names) {
    const QFileInfo existing(destination.filePath(name));
    if (existing.exists() || existing.isSymLink()) {
      error = QObject::tr("%1 already exists. Choose a separate folder for the project copy.").arg(existing.filePath());
      return false;
    }
  }
  QStringList moved;
  for (const auto& name : names) {
    if (!QDir().rename(staged.filePath(name), destination.filePath(name))) {
      error = QObject::tr("Cannot publish %1.").arg(destination.filePath(name));
      for (const auto& previous : moved)
        if (!QDir().rename(destination.filePath(previous), staged.filePath(previous)))
          error += QObject::tr("\nA partial copy remains at %1.").arg(destination.filePath(previous));
      return false;
    }
    moved.append(name);
  }
  return true;
}
}

bool Font::saveAs(const QString& fileName) {
  projectError.clear();
  if (m_path.isEmpty() || fileName.isEmpty()) return false;
  const QFileInfo target(fileName), original(m_path);
  if (target.absoluteFilePath() == original.absoluteFilePath()) return saveFile();
  if (target.exists() && target.canonicalFilePath() == original.canonicalFilePath()) {
    projectError = tr("The selected path points to the original project.");
    return false;
  }
  const QDir destination = target.absoluteDir(), source = original.absoluteDir();
  if (!QDir().mkpath(destination.path())) { projectError = tr("Cannot create %1.").arg(destination.path()); return false; }
  if (destination.canonicalPath() == source.canonicalPath()) {
    projectError = tr("Choose a different folder. Each project needs its own glyph sources.");
    return false;
  }
  QTemporaryDir work(destination.filePath(".vmf-copy-XXXXXX"));
  if (!work.isValid()) { projectError = work.errorString(); return false; }
  QDir staged(work.path());
  QSet<QString> ancestors;
  if (!copyTree(source, staged, destination.canonicalPath(), ancestors, projectError)) return false;

  if (original.fileName() != target.fileName()) {
    if (!staged.rename(original.fileName(), target.fileName())) {
      projectError = tr("Cannot create the project entry %1.").arg(target.fileName());
      return false;
    }
    // The layout engine loads the platform module by the entry file's stem.
    for (const auto& suffix : {".dylib", ".so", ".dll", ".wasm"}) {
      for (const auto& prefix : {QString(), QStringLiteral("lib")}) {
        for (const auto& debug : {QString(), QStringLiteral("d")}) {
          const auto oldName = prefix + original.completeBaseName() + debug + suffix;
          const auto newName = prefix + target.completeBaseName() + debug + suffix;
          if (oldName != newName && staged.exists(oldName) &&
              !QFile::copy(staged.filePath(oldName), staged.filePath(newName))) {
            projectError = tr("Cannot copy the layout module to %1.").arg(newName); return false;
          }
        }
      }
    }
  }

  QHash<const Glyph*, QString> overrides;
  QHash<Glyph*, QString> imagePaths;
  QHash<QString, QString> imported;
  for (auto* glyph : glyphs) {
    const auto image = glyph->image();
    if (image.path.isEmpty()) continue;
    const QFileInfo asset(source.absoluteFilePath(image.path));
    const auto relative = source.relativeFilePath(QDir::cleanPath(asset.absoluteFilePath()));
    QString path = relative;
    if (relative.startsWith("../") || QDir::isAbsolutePath(relative)) {
      const auto absolute = asset.canonicalFilePath();
      path = imported.value(absolute);
      if (path.isEmpty()) {
        const QString folder = QStringLiteral("images/imported");
        path = folder + "/" + asset.fileName();
        for (int i = 2; staged.exists(path); ++i)
          path = folder + "/" + QString::number(i) + "-" + asset.fileName();
        if (!asset.isFile() || !staged.mkpath(folder) || !QFile::copy(absolute, staged.filePath(path))) {
          projectError = tr("Cannot copy the linked image %1.").arg(asset.filePath()); return false;
        }
        imported.insert(absolute, path);
      }
    }
    if (path != image.path) {
      auto text = glyph->source();
      text.replace("%%backgroundimage:" + image.path + ",", "%%backgroundimage:" + path + ",");
      overrides.insert(glyph, text); imagePaths.insert(glyph, path);
    }
  }
  QVector<GlyphSourceDocument> parsed;
  if (!writeSources(staged, parsed, overrides)) return false;
  try {
    digitalkhatt::project::ProjectGlyphSources::load(staged.filePath(target.fileName()).toStdString());
  } catch (const std::exception& e) { projectError = QString::fromUtf8(e.what()); return false; }
  if (!publishCopy(staged, destination, projectError)) return false;

  m_path = target.absoluteFilePath();
  m_currentDir = destination.absolutePath();
  m_mpFont.setProjectFile(m_path.toStdString());
  m_fontName = QString::fromStdString(m_mpFont.fontName());
  previewFont_.reset();
  for (auto it = imagePaths.cbegin(); it != imagePaths.cend(); ++it) {
    const QSignalBlocker guard(it.key());
    auto image = it.key()->image(); image.path = it.value(); it.key()->setImage(image);
  }
  acceptSavedSources(parsed);
  for (auto* glyph : imagePaths.keys()) emit glyph->valueChanged("image");
  emit projectRelocated();
  return true;
}
