/*
 * Copyright (c) 2015-2020 DigitalKhatt contributors
 * SPDX-License-Identifier: MIT
 * See LICENSE in the repository root for the full license text.
 */

#include "knotitem.hpp"
#include "sourcelinks.hpp"

KnotItem::KnotItem(KnotType knottype, QGraphicsItem * parent)
	: QGraphicsObject(parent){

  // Keep the handle in viewport pixels. Its indexed local bounds must
  // remain stable when the view zooms between insertion and removal.
  setFlag(ItemIgnoresTransformations);
	setFlag(ItemSendsGeometryChanges);
	setCacheMode(DeviceCoordinateCache);
	//setZValue(-1);

	this->knottype = knottype;

	float penwidth = 1.5;

	switch (knottype) {
	case KnotItem::InCurve:{
		QColor col = QColor(4, 100, 166);
		this->pen = QPen(col);		
		this->pen.setCosmetic(true);
		this->pen.setWidthF(penwidth);
		
		this->brush = Qt::white;
		radius = 4;
		break;
	}
	case KnotItem::LeftControl:
		this->pen = QPen(Qt::cyan);		
		this->pen.setCosmetic(true);
		this->pen.setWidthF(penwidth);
		this->brush = Qt::white;
		radius = 3;
		break;
	case KnotItem::RightControl:
		this->pen = QPen(Qt::magenta);		
		this->pen.setCosmetic(true);
		this->pen.setWidthF(penwidth);
		this->brush = Qt::white;
		radius = 3;
		break;
	}

  disabledPen = pen;
  disabledPen.setColor(Qt::gray);
	
}

KnotItem::~KnotItem() {
	
}
QRectF KnotItem::boundingRect() const
{
  const auto extent = radius + 1.25; // Include the highlighted pen.
  return QRectF(-extent, -extent, 2 * extent, 2 * extent);
}
QPainterPath KnotItem::shape() const
{
  QPainterPath path;
  path.addEllipse(QPointF(), radius, radius);
  return path;
}
void KnotItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *)
{	
	
	painter->setRenderHint(QPainter::Antialiasing, true);

	

  if (data(SourceLinks::HighlightRole).toBool()) {
    painter->setBrush(QColor(255,193,70));
    auto linkedPen = this->pen;
    linkedPen.setColor(QColor(170,85,0));
    linkedPen.setWidthF(2.5);
    painter->setPen(linkedPen);
  }
  else if (isSelected()) {
		painter->setBrush(this->pen.color());
		painter->setPen(this->pen);
	}
	else {
		if (flags() & ItemIsMovable) {      
			painter->setBrush(this->brush);
			painter->setPen(this->pen);
		}
		else {
			painter->setBrush(Qt::gray);
			painter->setPen(disabledPen);
		}
		
	}

  painter->drawEllipse(QPointF(), radius, radius);
}
