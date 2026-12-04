/*
 * Copyright (c) 2015-2020 DigitalKhatt contributors
 * SPDX-License-Identifier: MIT
 * See LICENSE in the repository root for the full license text.
 */

#include "glyphview.hpp"
#include "contouritem.hpp"
#include "pairitem.hpp"
#include "glyphscene.hpp"
#include "glyph.hpp"
#include "glyphcellitem.hpp"
//#include <QGLWidget>




#include <QKeyEvent>

GlyphView::GlyphView(Glyph *glyph) {
	this->setRenderHint(QPainter::Antialiasing);
	//this->setViewportUpdateMode(QGraphicsView::BoundingRectViewportUpdate);
	this->setViewportUpdateMode(QGraphicsView::FullViewportUpdate);

	this->setWindowTitle("Glyph View");

	//this->setViewport(new QGLWidget(QGLFormat(QGL::SampleBuffers)));

	setResizeAnchor(QGraphicsView::ViewportAnchor::AnchorViewCenter);

	glyphscene = new GlyphScene(glyph);
	setScene(glyphscene);



	setDragMode(QGraphicsView::RubberBandDrag);

	setGlyph(glyph);

	setMouseTracking(true);
}

GlyphView::~GlyphView() {
	//disconnect();	
}

GlyphScene * GlyphView::getScene() {
	return glyphscene;
}
void GlyphView::setPictureName(const QString& name) {
  const auto previous=glyphscene->pictureName();
  if (previous==name) return;
  pictureCameras_[previous]={transform(),mapToScene(viewport()->rect().center())};
  glyphscene->setPictureName(name);
  const auto current=glyphscene->pictureName();
  if (pictureCameras_.contains(current)) {
    const auto camera=pictureCameras_.value(current);
    setTransform(camera.transform); centerOn(camera.center);
  } else {
    QRectF bounds;
    for (auto* item:glyphscene->items()) if (auto* contour=dynamic_cast<ContourItem*>(item))
      if (contour->pictureName()==current) bounds=contour->sceneBoundingRect();
    centerOn(bounds.center());
  }
  glyphscene->layoutAnchorLabels();
}

void GlyphView::setGlyph(Glyph * glyph) {
	m_glyph = glyph;
	glyphscene->setGlyph(glyph);
}

void GlyphView::resizeEvent(QResizeEvent *event) {
	//centerOn(contour);
	QGraphicsView::resizeEvent(event);
  if (glyphscene) glyphscene->layoutAnchorLabels();
}

/*
void GlyphView::drawBackground(QPainter *painter, const QRectF &rect)
{

	QPen pen = QPen(Qt::blue);
	pen.setWidth(2);
	pen.setCosmetic(true);

	{ // X- and Y-Axis drawing
		painter->setPen(pen);
		//painter->drawLine(sceneRect.left(), h_2, sceneRect.right(), h_2);     // X-Axis
		painter->drawLine(rect.left(), 0, rect.right(), 0);     // X-Axis
		//painter->drawLine(w_2, sceneRect.top(), w_2, sceneRect.bottom());  // Y-Axis
		painter->drawLine(0, rect.top(), 0, rect.bottom());  // Y-Axis
	}
}*/

void GlyphView::scaleView(qreal scaleFactor)
{
	qreal factor = transform().scale(scaleFactor, scaleFactor).mapRect(QRectF(0, 0, 1, 1)).width();
	if (factor < 0.07 || factor > 100)
		return;

	scale(scaleFactor, scaleFactor);
  glyphscene->layoutAnchorLabels();

}


void GlyphView::zoomIn()
{
	scaleView(qreal(1.2));
}

void GlyphView::zoomOut()
{
	scaleView(1 / qreal(1.2));
}
void GlyphView::keyPressEvent(QKeyEvent *event)
{
  if (!(event->modifiers() & ~Qt::ShiftModifier)) {
    const int step = event->modifiers().testFlag(Qt::ShiftModifier) ? 10 : 1;
    QPointF delta;
    switch (event->key()) {
      case Qt::Key_Left: delta.setX(-step); break;
      case Qt::Key_Right: delta.setX(step); break;
      case Qt::Key_Up: delta.setY(step); break;
      case Qt::Key_Down: delta.setY(-step); break;
    }
    if (!delta.isNull() && glyphscene->editSelectedKnots(GlyphScene::KnotEdit::Nudge, delta)) {
      event->accept(); return;
    }
  }
	//centerOn(contour);
	switch (event->key()) {
	case Qt::Key_Plus:
		zoomIn();
		break;
	case Qt::Key_Minus:
		zoomOut();
		break;
	case Qt::Key_Space:
	default:
		QGraphicsView::keyPressEvent(event);
	}
}
