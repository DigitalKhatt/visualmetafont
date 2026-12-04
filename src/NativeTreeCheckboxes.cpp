#include "NativeTreeCheckboxes.h"

#include <QtGlobal>

#if defined(Q_OS_MACOS) && QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#include <QImage>
#include <QOperatingSystemVersion>
#include <QPainter>
#include <QProxyStyle>
#include <QStyleOptionViewItem>
#include <QTreeView>
#include <QtMath>

namespace {
class MacTreeCheckStyle final : public QProxyStyle {
 public:
  using QProxyStyle::QProxyStyle;

  void drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                     QPainter* painter, const QWidget* widget) const override {
    const auto* item = qstyleoption_cast<const QStyleOptionViewItem*>(option);
    if (element != PE_IndicatorItemViewItemCheck || !item) {
      QProxyStyle::drawPrimitive(element, option, painter, widget);
      return;
    }
    if (item->rect.isEmpty()) return;

    // QTBUG-150017: AppKit draws the cell in local coordinates on macOS 27.
    // Let it paint at the origin, then place the native image in the tree cell.
    QStyleOptionViewItem local(*item);
    local.rect.moveTo(0, 0);
    const qreal scale = painter->device()->devicePixelRatioF();
    QImage image(qCeil(local.rect.width() * scale), qCeil(local.rect.height() * scale),
                 QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(scale);
    image.fill(Qt::transparent);
    QPainter nativePainter(&image);
    QProxyStyle::drawPrimitive(element, &local, &nativePainter, widget);
    nativePainter.end();
    painter->drawImage(item->rect.topLeft(), image);
  }
};
}

void useNativeTreeCheckboxes(QTreeView* tree) {
  if (QOperatingSystemVersion::current().majorVersion() < 27 ||
      !tree->style()->inherits("QMacStyle")) return;

  auto* style = new MacTreeCheckStyle(tree->style()->objectName());
  style->setParent(tree);
  tree->setStyle(style);
}
#else
void useNativeTreeCheckboxes(QTreeView*) {}
#endif
