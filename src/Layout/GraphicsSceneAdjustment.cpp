/*
 * Copyright (c) 2015-2020 DigitalKhatt contributors
 * SPDX-License-Identifier: MIT
 * See LICENSE in the repository root for the full license text.
 */

#include "OtLayout.h"
#include "GraphicsSceneAdjustment.h"

#include <QPainter>

GraphicsSceneAdjustment::GraphicsSceneAdjustment(bool isDrawBackground, bool isDark, QObject* parent)
    : isDrawBackground(isDrawBackground), isDark(isDark), QGraphicsScene(parent) {
}

GraphicsSceneAdjustment::~GraphicsSceneAdjustment() {
}

QRectF GraphicsSceneAdjustment::pageRect() const {
  const double scale = 1 << OtLayout::SCALEBY;
  return QRectF((-layout_.pageWidth + layout_.rightMargin) * scale,
      -layout_.topSpace * scale, layout_.pageWidth * scale, layout_.pageHeight * scale);
}

void GraphicsSceneAdjustment::setPageLayout(const digitalkhatt::PageLayout& layout) {
  layout_ = layout;
  // Changing the scroll range can make QGraphicsView replay the current move
  // with different scene coordinates, recursively editing the same anchor.
  if (mouseGrabberItem()) {
    boundsUpdatePending_ = true;
    return;
  }
  updateSceneBounds();
}

void GraphicsSceneAdjustment::mouseReleaseEvent(QGraphicsSceneMouseEvent* event) {
  QGraphicsScene::mouseReleaseEvent(event);
  if (boundsUpdatePending_ && !mouseGrabberItem()) updateSceneBounds();
}

void GraphicsSceneAdjustment::updateSceneBounds() {
  boundsUpdatePending_ = false;
  const double border = 20 * (1 << OtLayout::SCALEBY);
  setSceneRect(pageRect().united(itemsBoundingRect()).adjusted(-border, -border, border, border));
  invalidate(sceneRect(), QGraphicsScene::BackgroundLayer);
  update();
}

void GraphicsSceneAdjustment::drawBackground(QPainter* painter, const QRectF& rect) {
  // painter->setBrush(Qt::black);
  if (isDrawBackground) {
    painter->save();
    if (!isDark) {
      painter->setPen(QPen(Qt::black, digitalkhatt::PageLayout::borderStrokeWidth << OtLayout::SCALEBY));
    } else {
      painter->setPen(QPen(Qt::white, digitalkhatt::PageLayout::borderStrokeWidth << OtLayout::SCALEBY));
    }

    if (!isDark) {
      painter->setBrush(Qt::white);
    } else {
      painter->setBrush(Qt::black);
    }

    const double scale = 1 << OtLayout::SCALEBY;
    const QRectF page = pageRect();
    painter->drawRect(page);

    if (!isDark) {
      painter->setPen(QPen(Qt::darkGray, 20 << OtLayout::SCALEBY));
    } else {
      painter->setPen(QPen(Qt::white, 20 << OtLayout::SCALEBY));
    }

    painter->setBrush(Qt::NoBrush);
    painter->drawLine(QPointF(-layout_.textWidth() * scale, page.top()),
                      QPointF(-layout_.textWidth() * scale, page.bottom()));
    painter->drawLine(QPointF(0, page.top()), QPointF(0, page.bottom()));
    painter->restore();
  }
}
