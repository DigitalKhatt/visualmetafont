
#include "pathview.h"
#include "glyph.hpp"
#include "font.hpp"

#include <QPainter>


PathView::PathView(Glyph* glyph, QWidget* parent)
  : QWidget(parent)
{

  this->glyph = glyph;

  connect(this->glyph, &Glyph::valueChanged, this, &PathView::glyphChanged);

  setBackgroundRole(QPalette::Base);
  setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);

  //QTransform transform{ 3,0,0,3,0,0 };

  //this->path = glyph->getPath() * transform;
  //auto box = this->path.boundingRect();
  //this->path = this->path.translated(-box.left(), box.top());

  //this->path = glyph->getPath();
  //path.setFillRule(Qt::WindingFill);

  this->picture = glyph->getPicture();

}
void PathView::glyphChanged(QString name) {
  /*path = glyph->getPath();
  path.setFillRule(Qt::WindingFill);*/
  this->picture = glyph->getPicture();
  if (name != comparisonAxis_) samplesDirty_ = true;
  update();
}
void PathView::setComparisonAxis(const QString& key) {
  comparisonAxis_ = key;
  samplesDirty_ = true;
  update();
}
void PathView::refreshSamples() {
  samplesDirty_ = false;
  samples_.clear();
  for (const auto& axis : glyph->font->project.internalParameters()) {
    if (axis.key != comparisonAxis_) continue;
    const auto range = glyph->parameterRange(axis);
    const bool width = axis.metaPostIndex == 0 || axis.metaPostIndex == 1 || axis.key == "horizontalScale";
    const QStringList labels{width ? tr("Narrow") : tr("Minimum"), tr("Default"), width ? tr("Wide") : tr("Maximum")};
    for (double value : {range.first, axis.defaultValue, range.second}) {
      Sample sample;
      sample.label = QString("%1  %2").arg(labels[samples_.size()]).arg(value);
      if (auto edge = glyph->font->previewGlyph(glyph, glyph->name(), glyph->source(), {{axis.key, value}}, &sample.error))
        sample.picture = Glyph::getPicture(edge.get());
      samples_.append(sample);
    }
    break;
  }
}
QSize PathView::minimumSizeHint() const
{
  return QSize(160,160);
}

QSize PathView::sizeHint() const
{
  return QSize(300,320);
}


void PathView::paintEvent(QPaintEvent*)
{
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);

  if (!comparisonAxis_.isEmpty()) {
    if (samplesDirty_) refreshSamples();
    if (samples_.isEmpty()) return;
    const auto target = QRectF(contentsRect());
    const double cellWidth = target.width() / samples_.size();
    const double labelHeight = fontMetrics().height() + 8;
    double maxWidth = 1, top = 0, bottom = 0;
    for (const auto& sample : samples_) {
      const QRectF bounds(sample.picture.boundingRect());
      maxWidth = qMax(maxWidth, bounds.width());
      top = qMin(top, bounds.top()); bottom = qMax(bottom, bounds.bottom());
    }
    const double scale = qMin((cellWidth - 12) / maxWidth,
                              (target.height() - labelHeight - 12) / qMax(1., bottom - top));
    if (scale <= 0) return;
    const double baseline = labelHeight + (target.height() - labelHeight + scale * (top + bottom)) / 2;
    painter.fillRect(target, Qt::white);
    for (int i = 0; i < samples_.size(); ++i) {
      const auto& sample = samples_[i];
      const double x = i * cellWidth;
      const QRectF cell(x, 0, cellWidth, target.height());
      const QRectF box(sample.picture.boundingRect());
      painter.save(); painter.setClipRect(cell);
      painter.setPen(Qt::darkGray);
      painter.drawText(QRectF(x, 0, cellWidth, labelHeight), Qt::AlignCenter, sample.label);
      painter.setPen(QColor(200,200,200));
      painter.drawLine(QPointF(x+5, baseline), QPointF(x+cellWidth-5, baseline));
      if (!sample.error.isEmpty()) painter.drawText(cell, Qt::AlignCenter | Qt::TextWordWrap, tr("Preview unavailable"));
      else {
        const bool alignRight = comparisonAxis_ == "lefttatweel";
        const double origin = alignRight ? x + cellWidth - 6 - scale * box.right() : x + 6 - scale * box.left();
        painter.translate(origin, baseline); painter.scale(scale, -scale);
        painter.drawPicture(0, 0, sample.picture);
      }
      painter.restore();
    }
    return;
  }

  const auto box=QRectF(picture.boundingRect());
  const auto target=QRectF(contentsRect()).adjusted(8,8,-8,-8);
  if (box.isEmpty() || target.isEmpty()) return;
  const auto scale=qMin(target.width()/box.width(),target.height()/box.height());
  QTransform transform{scale,0,0,-scale,
      target.center().x()-scale*box.center().x(),target.center().y()+scale*box.center().y()};

  painter.setPen(Qt::NoPen);  
  painter.setBrush(Qt::black);
  //painter.drawPath(path * transform);
  painter.setTransform(transform);
  painter.drawPicture(0,0,picture);
}
