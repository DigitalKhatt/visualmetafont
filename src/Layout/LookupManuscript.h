#pragma once
#include <QJsonObject>
#include <QSizeF>
#ifndef __EMSCRIPTEN__
#include <QSqlDatabase>
#endif

struct ManuscriptWord {
  QByteArray svg;
  QSizeF sizeFU;
  QString note;
};

class LookupManuscript {
 public:
  LookupManuscript() = default;
  ~LookupManuscript();
  void close();
  bool open(const QString& path, QString& error);
  ManuscriptWord word(int page, int line, int ordinal, const QString& text, int markOffset = -1);

 private:
  Q_DISABLE_COPY(LookupManuscript)
#ifndef __EMSCRIPTEN__
  QSqlDatabase db_;
  int page_ = 0;
  QSizeF scale_;
  QJsonObject paths_;
#endif
};
