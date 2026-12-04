#ifndef PATHVIEW_H
#define PATHVIEW_H

#include <QPainterPath>
#include <QWidget>
#include "QPicture"

class Glyph;

class PathView : public QWidget
{
  Q_OBJECT

public:
  explicit PathView(Glyph* glyph, QWidget* parent = nullptr);

  QSize minimumSizeHint() const override;
  QSize sizeHint() const override;
  void setComparisonAxis(const QString& key);

public slots:    
  void glyphChanged(QString name);

protected:
  void paintEvent(QPaintEvent* event) override;

private:
  Glyph* glyph;
  //QPainterPath path;
  QPicture picture;
  QString comparisonAxis_;
  struct Sample { QString label; QPicture picture; QString error; };
  QVector<Sample> samples_;
  bool samplesDirty_ = true;
  void refreshSamples();
};

#endif // PATHVIEW_H
