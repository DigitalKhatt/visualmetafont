/*
 * Copyright (c) 2015-2020 DigitalKhatt contributors
 * SPDX-License-Identifier: MIT
 * See LICENSE in the repository root for the full license text.
 */

#pragma once

# include <QtCore>
# include <QtGui>



# include "mplibps.h"
#include "glyph.hpp"
#include "positioninganchors.hpp"
#include "knotcontrolleditem.hpp"



class ContourItem : public QGraphicsObject {
	Q_OBJECT

	friend class GlyphScene;
public:
	ContourItem(QGraphicsItem * parent = Q_NULLPTR);
	~ContourItem();

	QRectF boundingRect() const Q_DECL_OVERRIDE;
	void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget = 0) Q_DECL_OVERRIDE;
	
	
	void setFillEnabled(bool enable);
	void setFillGradient(const QColor &color1, const QColor &color2);
	void setPenWidth(int width);
	void setPenColor(const QColor &color);
	void setRotationAngle(int degrees);
	void setGlyph(Glyph* glyph, const QString& pictureName = {});
  void setOutlineVisible(bool visible);
  void setFinalPositions(bool enabled);
	void generateedge(MPFontGlyphSnapshot info, bool newelement = true);
  void layoutAnchorLabels();
  void setAnchorDisplayState(const QSet<QString>& hidden, int labelMode, const QString& selected);
  void setPictureName(const QString& name);
  QString pictureName() const { return pictureName_; }
  QStringList pictureNames() const { return pictureNames_; }
  bool hasEditablePaths() const;

private:

	
	QPainterPath mp_dump_solved_path(const MPGraphic* fill,int numsubpath, bool newelement = true,
      int sourcePath = -2, const MPGraphic* sourceGeometry = nullptr,
      const QTransform& sourceTransform = {});
  MPFontGlyphSnapshot pictureSnapshot_; // Keeps the knots held by scene items alive.
  QString pictureName_;
  QStringList pictureNames_;
  QMap<int,int> sourceBindings_;
  bool outlineVisible_ = true;
  bool finalPositions_ = true;

	Glyph* glyph = nullptr;
	QGraphicsPathItem* path;
	QGraphicsItem* parampoints;
	QGraphicsItemGroup* labels;
  QGraphicsPathItem* anchorLabels = nullptr;
  struct AnchorLabel {
    QPointF point;
    QGraphicsSimpleTextItem* text;
    QGraphicsLineItem* leader;
    QString key;
    QGraphicsPathItem* marker;
    int type;
    QGraphicsPathItem* origin = nullptr;
    QGraphicsLineItem* offset = nullptr;
  };
  QVector<AnchorLabel> anchorLabelItems;
  void appendAnchor(QString key, QString name, int type, QPointF point, QString detail,
                    const PositioningAnchors::Anchor* adjustment = nullptr);
  void setPositioningAnchors(const QVector<PositioningAnchors::Anchor>& anchors);
  void moveAnchor(AnchorLabel& anchor, QPointF point);
  QSet<QString> hiddenAnchorKeys_;
  QString selectedAnchorKey_;
  int anchorLabelMode_ = 0;
  void setAnchorsVisible(bool visible);
	QColor fillColor1;
	QColor fillColor2;
	int penWidth;
	QColor penColor;
	int rotationAngle;
	QMap<int, QMap<int, KnotControlledItem*> >  knotControlledItems;
	bool enableFill;
	
};
