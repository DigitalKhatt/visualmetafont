#include "LookupManuscript.h"
#include <QObject>
#ifndef __EMSCRIPTEN__
#include <QRectF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QSet>
#include <QUuid>
#include <QXmlStreamWriter>
#include <cmath>
#include <algorithm>
#include <zlib.h>

namespace {
void closeCatalog(QSqlDatabase& db) {
  if (!db.isValid()) return;
  const auto connection = db.connectionName();
  db = {};
  QSqlDatabase::removeDatabase(connection);
}
QByteArray inflatePage(const QByteArray& input) {
  // Vectors in catalog_page_art are a raw zlib stream, without Qt's size header.
  for (int size = 1024 * 1024; size <= 64 * 1024 * 1024; size *= 2) {
    QByteArray out(size, Qt::Uninitialized);
    uLongf len = size;
    int result = uncompress(reinterpret_cast<Bytef*>(out.data()), &len,
                            reinterpret_cast<const Bytef*>(input.constData()), input.size());
    if (result == Z_OK) {
      out.resize(int(len));
      return out;
    }
    if (result != Z_BUF_ERROR) break;
  }
  return {};
}
QString referenceText(QString s) {
  // The original, including CGJs, is always used for shaping.
  return s.remove(QChar(0x034f)).normalized(QString::NormalizationForm_D);
}
QSet<QString> markContours(QSqlDatabase& db, const QString& id, const QString& text, int offset,
                           const QString& reference) {
  if (offset < 0 || offset >= text.size() || !text.at(offset).isMark()) return {};
  const auto scalar = text.at(offset);
  // Match repeated signs by their ordinal in the word, including across CGJs.
  // Compositions without an exact source character have no contour highlight.
  if (text.count(scalar) != reference.count(scalar)) return {};
  int at = -1;
  for (int n = 0; n <= text.left(offset).count(scalar); ++n) at = reference.indexOf(scalar, at + 1);
  if (at < 0) return {};
  const auto catalogOffset = reference.left(at).toUcs4().size();
  QSqlQuery q(db);
  q.prepare("SELECT word_offset,source_character,verdict,path_ids FROM native_marks WHERE word_id=?");
  q.addBindValue(id);
  if (!q.exec()) return {};
  QSet<QString> group, other;
  bool matched = false;
  while (q.next()) {
    const bool selected =
        !q.value(0).isNull() && q.value(0).toInt() == catalogOffset && q.value(1).toString() == scalar;
    if (selected) {
      const QString verdict = q.value(2).toString();
      if (matched || (verdict != "match" && verdict != "accepted-form")) return {};
      matched = true;
    }
    for (const auto& path : QJsonDocument::fromJson(q.value(3).toByteArray()).array())
      (selected ? group : other).insert(path.toString());
  }
  if (group.intersects(other)) return {};
  return group;
}
}  // namespace
LookupManuscript::~LookupManuscript() { close(); }
void LookupManuscript::close() {
  closeCatalog(db_);
  page_ = 0;
  paths_ = {};
}
bool LookupManuscript::open(const QString& path, QString& error) {
  auto db = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
  db.setConnectOptions("QSQLITE_OPEN_READONLY");
  db.setDatabaseName(path);
  if (db.open()) {
    QSqlQuery q(db);
    if (q.exec("SELECT w.id,w.line,w.ordinal,w.text,w.x,w.y,w.w,w.h,a.vectors,c.pdf_to_raster FROM words w "
               "JOIN catalog_page_art a ON a.page_id=w.page_id "
               "JOIN catalog_coordinates c ON c.page_id=w.page_id LIMIT 0")) {
      closeCatalog(db_);
      db_ = db;
      page_ = 0;
      paths_ = {};
      return true;
    }
    error = q.lastError().text();
  } else
    error = db.lastError().text();
  closeCatalog(db);
  return false;
}
ManuscriptWord LookupManuscript::word(int page, int line, int ordinal, const QString& text,
                                      int markOffset) {
  const auto missing = [](QString reason) { return ManuscriptWord{{}, {}, std::move(reason)}; };
  if (!db_.isOpen()) return missing(QObject::tr("Choose the manuscript catalog to compare this word."));
  const QString pageId = QString("page%1").arg(page, 3, 10, QChar('0'));
  QSqlQuery q(db_);
  q.prepare("SELECT text,x,y,w,h,id FROM words WHERE page_id=? AND line=? AND ordinal=?");
  q.addBindValue(pageId);
  q.addBindValue(line);
  q.addBindValue(ordinal);
  if (!q.exec()) return missing(q.lastError().text());
  if (!q.next() || referenceText(text) != referenceText(q.value(0).toString()))
    return missing(QObject::tr("No matching manuscript word at this address."));
  QRectF box(q.value(1).toDouble(), q.value(2).toDouble(), q.value(3).toDouble(), q.value(4).toDouble());
  const auto group = markContours(db_, q.value(5).toString(), text, markOffset, q.value(0).toString());
  if (box.isEmpty()) return missing(QObject::tr("No word bounds in the catalog."));
  if (page_ != page) {
    q.prepare(
        "SELECT pdf_to_raster,vectors FROM catalog_coordinates JOIN catalog_page_art USING(page_id) WHERE "
        "page_id=?");
    q.addBindValue(pageId);
    if (!q.exec() || !q.next()) return missing(QObject::tr("Page artwork is unavailable."));
    const auto m = QJsonDocument::fromJson(q.value(0).toByteArray()).array();
    const double xx = m.at(0).toDouble(), yy = m.at(3).toDouble();
    if (m.size() != 6 || !std::isfinite(xx) || !std::isfinite(yy) || xx <= 0 || yy <= 0 ||
        m.at(1).toDouble() != 0 || m.at(2).toDouble() != 0)
      return missing(QObject::tr("Unsupported manuscript page transform."));
    const auto paths =
        QJsonDocument::fromJson(inflatePage(q.value(1).toByteArray())).object().value("paths").toObject();
    if (paths.isEmpty()) return missing(QObject::tr("Cannot read this page’s vector outlines."));
    paths_ = paths;
    page_ = page;
    scale_ = QSizeF(66.0 / xx, 66.0 / yy);
  }
  const auto prefix = QString("l%1-w%2-p").arg(line).arg(ordinal);
  const bool highlight = !group.isEmpty() && std::all_of(group.begin(), group.end(), [&](const auto& k) {
    return k.startsWith(prefix) && !paths_.value(k).toObject().value("d").toString().isEmpty();
  });
  QByteArray svg;
  QXmlStreamWriter xml(&svg);
  xml.writeStartElement("svg");
  xml.writeDefaultNamespace("http://www.w3.org/2000/svg");
  xml.writeAttribute("viewBox", QString("%1 %2 %3 %4")
                                    .arg(box.x(), 0, 'f', 5)
                                    .arg(box.y(), 0, 'f', 5)
                                    .arg(box.width(), 0, 'f', 5)
                                    .arg(box.height(), 0, 'f', 5));
  xml.writeAttribute("preserveAspectRatio", "none");
  bool hasInk = false;
  for (auto it = paths_.constBegin(); it != paths_.constEnd(); ++it) {
    if (!it.key().startsWith(prefix)) continue;
    const auto path = it.value().toObject();
    if (path.value("d").toString().isEmpty()) continue;
    hasInk = true;
    xml.writeEmptyElement("path");
    xml.writeAttribute("d", path.value("d").toString());
    if (highlight && group.contains(it.key())) xml.writeAttribute("fill", "#007d75");
    xml.writeAttribute("fill-rule", path.value("fillRule").toString("nonzero"));
  }
  xml.writeEndElement();
  if (!hasInk) return missing(QObject::tr("No word outlines in the catalog."));
  QString note = QObject::tr("1441 manuscript");
  if (page <= 2) note += QObject::tr(" (smaller opening pages)");
  if (markOffset >= 0)
    note += highlight ? QObject::tr(" (matched mark in teal)") : QObject::tr(" (whole word only)");
  return {svg, QSizeF(box.width() * scale_.width(), box.height() * scale_.height()), note};
}
#else
LookupManuscript::~LookupManuscript() = default;
void LookupManuscript::close() {}
bool LookupManuscript::open(const QString&, QString& error) {
  error = QObject::tr("Local manuscript catalogs are available in the desktop editor.");
  return false;
}
ManuscriptWord LookupManuscript::word(int, int, int, const QString&, int) {
  return {{}, {}, QObject::tr("Use the desktop editor to load local manuscript vectors.")};
}
#endif
