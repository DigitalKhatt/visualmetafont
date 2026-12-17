#pragma once
#include <QObject>
#include <QMap>
#include <QStringList>
#include <QPoint>
#include <QVector>
#include <memory>

class Glyph;
class Font;
class OtLayout;

// One lazily created preview per project, shared by every glyph window.
class PositioningAnchors : public QObject {
  Q_OBJECT
 public:
  struct Anchor {
    QString key, name, detail;
    QPoint calculated, resolved, adjustment;
  };
  static PositioningAnchors* forFont(Font*);
  static void saveLayout(const QString& path, const OtLayout&);
  ~PositioningAnchors() override;
  QStringList lookups(Glyph*);
  QVector<Anchor> anchors(Glyph*, const QString& lookup);
  void adjust(Glyph*, const QString& key, QPoint movement, bool reset = false);
  void watchLayout(QObject* owner, OtLayout*);
  void reload();

 signals:
  void reloaded();
  void saved(QString glyph);
  void error(QString message);

 private:
  explicit PositioningAnchors(Font*);
  struct Preview;
  Preview& preview(Glyph*);
  Font* font_;
  std::unique_ptr<Preview> preview_;
  QMap<QObject*, OtLayout*> layouts_;
};
