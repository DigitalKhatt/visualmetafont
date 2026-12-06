#include "nibenvelope.h"
#include "metapostnumber.hpp"
#include <QScopedValueRollback>
#include <QTimer>

static QPainterPath picturePath(const MPGlyph* picture, std::vector<nibenvelope::CubicSegment>* segments = nullptr) {
  QPainterPath path;
  for (const auto* object = picture ? picture->body() : nullptr; object; object = object->next) {
    if ((object->type != mp_stroked_code && object->type != mp_fill_code) || !object->path)
      continue;
    const auto* first = object->path;
    path.moveTo(first->x_coord, first->y_coord);
    auto* p = first;
    do {
      const auto* q = p->next;
      if (q == first && first->data.types.left_type == mp_endpoint)
        break;
      nibenvelope::CubicSegment segment{{p->x_coord, p->y_coord}, {p->right_x, p->right_y},
                                       {q->left_x, q->left_y}, {q->x_coord, q->y_coord}};
      path.cubicTo(segment.c1, segment.c2, segment.p1);
      if (segments) segments->push_back(segment);
      p = q;
    } while (p != first);
    // The editor's centerline is the first path in the trajectory picture.
    segments = nullptr;
  }
  return path;
}

static double normalizeDeg(double a) {
  while (a <= -180.0) a += 360.0;
  while (a > 180.0) a -= 360.0;
  return a;
}

static double oppositeDeg(double a) {
  return normalizeDeg(a + 180.0);
}
static double clampTension(double t) {
  return std::clamp(t, 0.75, 10.0);
}

namespace nibenvelope {

KnotItem::KnotItem(
    int index,
    QGraphicsItem* parent)
    : QGraphicsEllipseItem(parent),
      m_index(index) {
  setRect(-5, -5, 10, 10);

  setBrush(Qt::red);

  setFlag(ItemIsMovable);
  setFlag(ItemSendsGeometryChanges);
  setFlag(ItemIsSelectable);
}

QVariant KnotItem::itemChange(GraphicsItemChange change, const QVariant& value) {
  if (change == ItemPositionHasChanged) {
    emit moved(m_index, value.toPointF());
  }
  return QGraphicsEllipseItem::itemChange(change, value);
}

// The glyph can tag its open centerline and attach [width, height, radius, angle]
// for each knot. Both the guides and the pen then use the glyph's evaluated values.
static QVector<Knot> readStroke(const MPGlyph* picture, bool& linearRotation) {
  const auto* line = picture ? picture->body() : nullptr;
  if (!line || !line->isPaint() || line->preScript != "vmf.rasterStroke" || !line->path ||
      line->path->data.types.left_type != mp_endpoint)
    return {};
  const auto description = QJsonDocument::fromJson(QByteArray::fromStdString(line->postScript));
  const auto poses = description.isArray() ? description.array() : description.object().value("poses").toArray();
  std::vector<CubicSegment> segments;
  picturePath(picture, &segments);
  if (poses.isEmpty() || size_t(poses.size()) != segments.size() + 1) return {};

  QVector<Knot> knots;
  for (const auto& entry : poses) {
    const auto row = entry.toArray();
    if (row.size() != 4 || !std::all_of(row.begin(), row.end(), [](const QJsonValue& v) {
          return v.isDouble() && std::isfinite(v.toDouble());
        }) || row[0].toDouble() <= 0 || row[1].toDouble() <= 0 || row[2].toDouble() < 0)
      return {};
    Knot k;
    const auto i = size_t(knots.size());
    k.pos = i ? segments[i - 1].p1 : QPointF(line->path->x_coord, line->path->y_coord);
    if (i) k.inControl = segments[i - 1].c2 - k.pos;
    if (i < segments.size()) k.outControl = segments[i].c1 - k.pos;
    k.penParams = {row[0].toDouble(), row[1].toDouble(), row[2].toDouble()};
    k.penAngle = row[3].toDouble();
    knots.append(k);
  }
  linearRotation = description.object().value("rotation").toString() == QStringLiteral("linear");
  return knots;
}

PenStrokeEditor::PenStrokeEditor(Font* font, QWidget* parent, Mode mode, const MPGlyph* savedStroke, const MPGlyph* nib)
    : QWidget(parent), m_mode(mode), m_font(font) {
  m_scene = new QGraphicsScene(this);
  auto* view = new StrokeGraphicsView(m_scene, this);
  m_view = view;
  view->setRenderHint(QPainter::Antialiasing);
  view->setDragMode(QGraphicsView::RubberBandDrag);
  view->scale(1.0, -1.0);
  connect(view, &StrokeGraphicsView::shiftClicked, this, &PenStrokeEditor::addKnotAt);

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  if (m_mode == Mode::Raster) {
    createRasterControls(layout);
    view->setBackgroundBrush(Qt::white);
    m_inkItem = m_scene->addPixmap({});
    m_inkItem->setShapeMode(QGraphicsPixmapItem::BoundingRectShape);
    m_inkItem->setAcceptedMouseButtons(Qt::NoButton);
    m_inkItem->setZValue(-2);
    m_stepMarkers = m_scene->addPath({}, QPen(Qt::NoPen), QColor(0, 115, 110));
    m_stepMarkers->setAcceptedMouseButtons(Qt::NoButton);
    m_stepMarkers->setZValue(2);
  }
  layout->addWidget(view);

  m_trajectoryItem = new QGraphicsPathItem();
  m_trajectoryItem->setPen(QPen(Qt::blue, 2));
  m_trajectoryItem->setZValue(0);
  m_scene->addItem(m_trajectoryItem);

  m_envelopeItem = new EnvelopeItem();
  QColor color(Qt::blue);
  color.setAlphaF(0.2);
  m_envelopeItem->setBrush(color);
  m_envelopeItem->setPen(QPen(Qt::blue, 2));
  m_envelopeItem->setZValue(0);
  m_scene->addItem(m_envelopeItem);

  if (m_mode == Mode::Raster)
    m_envelopeItem->setZValue(-1);

  if (m_mode == Mode::Raster) {
    bool linearRotation = true;
    m_knots = readStroke(savedStroke, linearRotation);
    const QSignalBlocker blocker(m_linearRotation);
    m_linearRotation->setChecked(linearRotation);
    const auto* body = nib ? nib->body() : nullptr;
    if (!m_knots.isEmpty() && body && !body->next && body->isPaint() && body->path &&
        body->path->data.types.left_type != mp_endpoint) {
      const auto path = picturePath(nib);
      const auto bounds = path.boundingRect();
      if (!bounds.isEmpty())
        m_nibProfile = QTransform::fromScale(1 / bounds.width(), 1 / bounds.height()).map(path.translated(-bounds.center()));
    }
  }
  if (m_knots.isEmpty()) {
    addKnotAt(QPointF(700, 350));
  } else {
    rebuildSceneItems(true);
    const auto bounds = m_envelopeItem->path().boundingRect().adjusted(-45, -45, 45, 45);
    QTimer::singleShot(0, view, [view, bounds] { view->fitInView(bounds, Qt::KeepAspectRatio); });
  }
}
void PenStrokeEditor::knotMoved(int index, QPointF p) {
  if (index < 0 || index >= m_knots.size())
    return;

  m_knots[index].pos = p;
  rebuild(false);
}

void PenStrokeEditor::penAngleChanged(int index, qreal angleDeg) {
  if (index < 0 || index >= m_knots.size())
    return;

  m_knots[index].penAngle = angleDeg;
  m_penItems[index]->setPenAngle(angleDeg);
  if (m_mode == Mode::Raster)
    updateRasterInk();
  else
    rebuild(false);
}
void PenStrokeEditor::rebuild(bool rebuildHandles) {
  const auto glyphInfo = m_knots.size() >= 2 ? render() : nullptr;
  if (m_mode == Mode::MetaPost)
    m_envelopeItem->setEnvelope(glyphInfo ? &glyphInfo->currentPicture : nullptr);

  m_segments.clear();
  const auto* trajectory = glyphInfo ? glyphInfo->picture("trajectoryPic") : nullptr;
  const auto trajectoryPath = picturePath(trajectory, &m_segments);
  m_trajectoryItem->setPath(trajectoryPath);

  if (rebuildHandles)
    rebuildControlHandles();
  // A failed render during a drag must leave the active handle alive.
  else if (!m_segments.empty())
    updateControlHandles();

  for (int i = 0; i < m_knots.size(); ++i) {
    const Knot& k = m_knots[i];

    m_penItems[i]->setPos(k.pos);
    m_penItems[i]->setParams(k.penParams);
    if (m_mode != Mode::Raster) m_penItems[i]->setPenAngle(k.penAngle);
  }
  if (m_mode == Mode::Raster)
    updateRasterInk();
}

void EnvelopeItem::setEnvelope(const MPGlyph* edge) {
  setPath(picturePath(edge));
}

static QString mpPoint(QPointF p) {
  return QString("(%1,%2)").arg(metapostNumber(p.x()), metapostNumber(p.y()));
}

static QString painterPathToMetaPost(const QPainterPath& path, bool declareContours = false) {
  QString source = declareContours ? QStringLiteral("path strokeContour[];\n") : QString();
  QPointF start;
  int contour = 0;
  for (int i = 0; i < path.elementCount();) {
    const auto element = path.elementAt(i++);
    if (element.isMoveTo()) {
      if (contour) source += ";\n";
      if (declareContours) source += QString("strokeContour[%1] := ").arg(contour);
      ++contour;
      start = element;
      source += mpPoint(start);
      continue;
    }
    QPointF end = element;
    if (element.isCurveTo()) {
      const QPointF control2 = path.elementAt(i++);
      end = path.elementAt(i++);
      source += QString("\n.. controls %1 and %2 .. ").arg(mpPoint(element), mpPoint(control2));
    } else {
      source += "\n-- ";
    }
    const bool closed = end == start && (i == path.elementCount() || path.elementAt(i).isMoveTo());
    source += closed ? QStringLiteral("cycle") : mpPoint(end);
  }
  return source + ";\n";
}

void PenStrokeEditor::createRasterControls(QVBoxLayout* layout) {
  auto* row = new QHBoxLayout;
  layout->addLayout(row);
  row->addWidget(new QLabel(tr("View"), this));
  m_display = new QComboBox(this);
  m_display->addItems({tr("Ink and contour"), tr("Raster ink"), tr("Cubic contour")});
  row->addWidget(m_display);
  row->addSpacing(8);
  row->addWidget(new QLabel(tr("Fit tolerance"), this));
  m_fitTolerance = new QDoubleSpinBox(this);
  m_fitTolerance->setRange(0.25, 4.0);
  m_fitTolerance->setSingleStep(0.25);
  m_fitTolerance->setValue(0.75);
  m_fitTolerance->setSuffix(tr(" px"));
  m_fitTolerance->setKeyboardTracking(false);
  m_fitTolerance->setToolTip(tr("Maximum fitting error at sampled outline points, in raster pixels."));
  row->addWidget(m_fitTolerance);
  m_guides = new QCheckBox(tr("Editing guides"), this);
  m_guides->setObjectName(QStringLiteral("editingGuides"));
  m_guides->setChecked(true);
  row->addWidget(m_guides);
  m_linearRotation = new QCheckBox(tr("Linear nib rotation"), this);
  m_linearRotation->setObjectName(QStringLiteral("linearNibRotation"));
  m_linearRotation->setToolTip(tr("Turn from the first nib angle to the last in proportion to distance along the path."));
  m_copyPaths = new QPushButton(tr("Copy MetaPost paths"), this);
  row->addWidget(m_copyPaths);
  row->addStretch();
  const auto addZoom = [&](const QString& label, const QString& name, QKeySequence::StandardKey key, double factor) {
    auto* button = new QToolButton(this);
    button->setText(label);
    button->setAccessibleName(name);
    button->setShortcut(QKeySequence(key));
    button->setToolTip(tr("%1 (%2)").arg(name, button->shortcut().toString(QKeySequence::NativeText)));
    connect(button, &QToolButton::clicked, this, [this, factor] {
      const auto zoom = m_view->transform().m11() * factor;
      if (zoom >= 0.125 && zoom <= 32) m_view->scale(factor, factor);
    });
    row->addWidget(button);
  };
  addZoom(QStringLiteral("−"), tr("Zoom out"), QKeySequence::ZoomOut, 0.5);
  addZoom(QStringLiteral("+"), tr("Zoom in"), QKeySequence::ZoomIn, 2.0);
  row->addWidget(new QLabel(tr("Shift-click to add a knot"), this));

  auto* sweepRow = new QHBoxLayout;
  layout->addLayout(sweepRow);
  sweepRow->addWidget(new QLabel(tr("Sweep tolerance"), this));
  m_sweepTolerance = new QDoubleSpinBox(this);
  m_sweepTolerance->setObjectName(QStringLiteral("sweepTolerance"));
  m_sweepTolerance->setDecimals(3);
  m_sweepTolerance->setRange(0.01, 10);
  m_sweepTolerance->setValue(defaultSweepTolerance);
  m_sweepTolerance->setSingleStep(0.05);
  m_sweepTolerance->setSuffix(tr(" font units"));
  m_sweepTolerance->setToolTip(tr("Maximum geometric error at the moving nib edge before rasterization."));
  m_sweepTolerance->setKeyboardTracking(false);
  sweepRow->addWidget(m_sweepTolerance);
  m_showSteps = new QCheckBox(this);
  m_showSteps->setObjectName(QStringLiteral("showSweepSteps"));
  m_showSteps->setToolTip(tr("Mark the pen positions used to sweep the stroke, including entry and lift."));
  sweepRow->addWidget(m_showSteps);
  sweepRow->addWidget(m_linearRotation);
  sweepRow->addStretch();
  connect(m_display, qOverload<int>(&QComboBox::currentIndexChanged), this, &PenStrokeEditor::updateRasterView);
  connect(m_guides, &QCheckBox::toggled, this, &PenStrokeEditor::updateRasterView);
  connect(m_showSteps, &QCheckBox::toggled, this, [this](bool show) { m_stepMarkers->setVisible(show); });
  connect(m_sweepTolerance, qOverload<double>(&QDoubleSpinBox::valueChanged), this, &PenStrokeEditor::updateRasterInk);
  connect(m_linearRotation, &QCheckBox::toggled, this, &PenStrokeEditor::updateRasterInk);
  connect(m_fitTolerance, qOverload<double>(&QDoubleSpinBox::valueChanged), this, &PenStrokeEditor::updateRasterFit);
  connect(m_copyPaths, &QPushButton::clicked, this, [this] {
    QApplication::clipboard()->setText(painterPathToMetaPost(m_envelopeItem->path(), true));
  });
}

void PenStrokeEditor::updateRasterInk() {
  std::optional<StrokeRotation> rotation;
  if (m_linearRotation->isChecked() && !m_knots.isEmpty() && m_segments.size() + 1 == size_t(m_knots.size()))
    rotation.emplace(m_segments, m_knots.first().penAngle, m_knots.last().penAngle);
  for (int i = 0; i < m_knots.size(); ++i) {
    const double angle = rotation ? rotation->atKnot(i) : m_knots[i].penAngle;
    m_penItems[i]->setPenAngle(angle);
    m_angleHandles[i]->setAngleDeg(angle);
    m_angleHandles[i]->setVisible(!rotation || i == 0 || i == m_knots.size() - 1);
  }
  m_raster = sweepNib(m_knots, m_segments, m_nibProfile, rotation ? &*rotation : nullptr, m_sweepTolerance->value());
  QPainterPath marks;
  for (const double t : m_raster.steps) {
    const size_t i = m_segments.empty() ? 0 : std::min(size_t(t), m_segments.size() - 1);
    const auto p = m_segments.empty() ? m_knots.first().pos : m_segments[i].at(t - i);
    marks.addEllipse(p, 1.8, 1.8);
  }
  m_stepMarkers->setPath(marks);
  m_stepMarkers->setVisible(m_showSteps->isChecked());
  m_showSteps->setText(tr("Show steps (%1)").arg(m_raster.steps.empty() ? 0 : m_raster.steps.size() - 1));
  QPixmap ink;
  if (!m_raster.coverage.isNull()) {
    QImage image(m_raster.coverage.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor(40, 46, 54));
    image.setAlphaChannel(m_raster.coverage);
    ink = QPixmap::fromImage(image);
  }
  m_inkItem->setPixmap(ink);
  m_inkItem->setTransform(m_raster.pixelToScene);
  updateRasterFit();
}

void PenStrokeEditor::updateRasterFit() {
  const auto outline = fitInkContours(m_raster.coverage, m_fitTolerance->value());
  m_envelopeItem->setPath(m_raster.pixelToScene.map(outline));
  m_copyPaths->setEnabled(!outline.isEmpty());
  updateRasterView();
}

void PenStrokeEditor::updateRasterView() {
  const bool showInk = m_display->currentIndex() != 2;
  m_inkItem->setVisible(showInk);
  m_envelopeItem->setVisible(m_display->currentIndex() != 1);
  QPen contourPen(QColor(215, 81, 32), 1.5);
  contourPen.setCosmetic(true);
  m_envelopeItem->setPen(showInk ? contourPen : QPen(Qt::NoPen));
  m_envelopeItem->setBrush(showInk ? QBrush(Qt::NoBrush) : QBrush(QColor(40, 46, 54)));

  const bool guides = m_guides->isChecked();
  m_trajectoryItem->setVisible(guides);
  for (auto* pen : m_penItems) pen->setVisible(guides);
  for (auto* knot : m_knotItems) knot->setVisible(guides);
  for (const auto& control : m_controlHandleGraphics) {
    control.line->setVisible(guides);
    control.handle->setVisible(guides);
  }
}

MPFontGlyphSnapshot PenStrokeEditor::render() {
  if (m_mode == Mode::MetaPost && !m_font->supportsPenStrokes()) return nullptr;
  QString source = QString("beginchar(alternatechar,%1,0,-1,-1);\n"
                   "save trajectory,trajectoryPic; path trajectory; picture trajectoryPic;\n"
                   "trajectory := ").arg(MPFont::AlternateScratchCode);
  for (int i = 0; i < m_knots.size(); ++i) {
    const Knot& k = m_knots[i];
    if (i > 0) {
      const Knot& prev = m_knots[i - 1];
      if (prev.outControl && k.inControl)
        source += QString(" .. controls %1 and %2 .. ").arg(mpPoint(prev.pos + *prev.outControl), mpPoint(k.pos + *k.inControl));
      else if (prev.rightTension == 1.0 && k.leftTension == 1.0)
        source += " ... ";
      else
        source += QString(" .. tension %1 and %2 .. ").arg(metapostNumber(prev.rightTension), metapostNumber(k.leftTension));
    }
    if (k.inDirDeg && i != 0)
      source += QString("{dir %1}").arg(metapostNumber(*k.inDirDeg));
    source += mpPoint(k.pos);
    if (k.outDirDeg && (i == 0 || k.outDirDeg != k.inDirDeg))
      source += QString("{dir %1}").arg(metapostNumber(*k.outDirDeg));
  }
  source += ";\ntrajectoryPic := image(draw trajectory withpen nullpen);\n";
  if (m_mode == Mode::MetaPost) {
    source += "save result,penpath,outlines,i_; path result,penpath[];\n";
    for (int i = 0; i < m_knots.size(); ++i) {
      const auto& pen = m_knots[i].penParams;
      source += QString("penpath[%1] := ").arg(i) +
                painterPathToMetaPost(createRoundedRectPen(pen.width, pen.height, pen.radius));
    }
    source += "pen_stroke(\n";
    for (int i = 0; i < m_knots.size(); ++i)
      source += QString("nib(penpath[%1] rotated %2)(%1);\n").arg(i).arg(metapostNumber(m_knots[i].penAngle));
    source += ")(trajectory)(result);\nfind_outlines(result)(outlines);\n"
              "numeric i_; i_:=0; forever: exitif not known outlines[incr i_]; fill outlines[i_]; endfor\n";
  }
  source += "endchar;\n";

  const QScopedValueRollback<QVector<QString>> pictures(m_font->pictureNames, {QStringLiteral("trajectoryPic")});
  try {
    m_font->executeMetaPost(source.toLatin1().toStdString());
  } catch (const std::exception& e) {
    qWarning().noquote() << "Pen Stroke Editor:" << e.what();
    return nullptr;
  }

  return m_font->getMPGlyphInfo(MPFont::AlternateScratchCode);
}
void PenStrokeEditor::addKnotAt(QPointF scenePos) {
  int insertIndex = m_knots.size();

  for (QGraphicsItem* item : m_scene->selectedItems()) {
    auto* knotItem = dynamic_cast<KnotItem*>(item);
    if (knotItem) {
      insertIndex = knotItem->index() + 1;
      break;
    }
  }

  Knot k;
  k.pos = scenePos;
  if (insertIndex > 0) {
    if (!m_nibProfile.isEmpty()) k.penParams = m_knots[insertIndex - 1].penParams;
    if (!m_nibProfile.isEmpty() || (m_mode == Mode::Raster && m_linearRotation->isChecked()))
      k.penAngle = m_knots[insertIndex - 1].penAngle;
  }
  if (insertIndex > 0 && insertIndex < m_knots.size()) {
    m_knots[insertIndex - 1].outControl.reset();
    m_knots[insertIndex].inControl.reset();
  }
  m_knots.insert(insertIndex, k);

  rebuildSceneItems(true);
}
void PenStrokeEditor::keyPressEvent(QKeyEvent* ev) {
  if (ev->key() == Qt::Key_Delete ||
      ev->key() == Qt::Key_Backspace) {
    removeSelectedKnot();
    return;
  }

  QWidget::keyPressEvent(ev);
}
void PenStrokeEditor::removeSelectedKnot() {
  int removeIndex = -1;

  for (QGraphicsItem* item : m_scene->selectedItems()) {
    auto* knotItem = dynamic_cast<KnotItem*>(item);
    if (knotItem) {
      removeIndex = knotItem->index();
      break;
    }
  }

  if (removeIndex < 0)
    return;

  if (m_knots.size() <= (m_mode == Mode::Raster ? 1 : 2))
    return;

  m_knots.removeAt(removeIndex);
  if (removeIndex > 0 && removeIndex < m_knots.size()) {
    auto& outgoing = m_knots[removeIndex - 1].outControl;
    auto& incoming = m_knots[removeIndex].inControl;
    if (outgoing.has_value() != incoming.has_value()) {
      outgoing.reset();
      incoming.reset();
    }
  } else if (removeIndex == 0) {
    m_knots.first().inControl.reset();
  } else {
    m_knots.last().outControl.reset();
  }
  rebuildSceneItems(true);
}
void PenStrokeEditor::rebuildSceneItems(bool rebuildHandles) {
  qDeleteAll(m_knotItems);
  qDeleteAll(m_penItems);
  m_knotItems.clear();
  m_angleHandles.clear();
  m_penItems.clear();

  for (int i = 0; i < m_knots.size(); ++i) {
    const Knot& k = m_knots[i];
    auto* penItem = new PenItem(i, m_mode == Mode::Raster ? 0.5 : 10.0, m_nibProfile);
    penItem->setPos(k.pos);
    penItem->setParams(k.penParams);
    penItem->setPenAngle(k.penAngle);
    penItem->setZValue(5);

    m_scene->addItem(penItem);
    m_penItems.append(penItem);

    connect(penItem, &PenItem::paramsChanged, this, &PenStrokeEditor::penParamsChanged);
  }

  for (int i = 0; i < m_knots.size(); ++i) {
    const Knot& k = m_knots[i];

    auto* knotItem = new KnotItem(i);
    knotItem->setPos(k.pos);
    knotItem->setZValue(20);
    knotItem->setFlag(QGraphicsItem::ItemIsSelectable);
    m_scene->addItem(knotItem);

    m_knotItems.append(knotItem);

    connect(knotItem, &KnotItem::moved, this, &PenStrokeEditor::knotMoved);

    auto* angleHandle = new PenAngleHandleItem(i, k.penAngle, knotItem);
    m_angleHandles.append(angleHandle);
    angleHandle->setZValue(10);

    connect(angleHandle, &PenAngleHandleItem::angleChanged, this, &PenStrokeEditor::penAngleChanged);
  }

  rebuild(rebuildHandles);
}
void PenStrokeEditor::clearControlHandles() {
  for (auto& h : m_controlHandleGraphics) {
    delete h.handle;
    delete h.line;
  }

  m_controlHandleGraphics.clear();
}
void PenStrokeEditor::rebuildControlHandles() {
  clearControlHandles();

  for (int i = 0; i < m_segments.size(); ++i) {
    const CubicSegment& s = m_segments[i];

    {
      auto* line = m_scene->addLine(QLineF(s.p0, s.c1), QPen(Qt::gray, 1, Qt::DashLine));

      auto* handle = new ControlHandleItem(i, HandleKind::OutHandle);
      handle->setPos(s.c1);
      m_scene->addItem(handle);

      connect(handle, &ControlHandleItem::moved, this, &PenStrokeEditor::controlHandleMoved);

      m_controlHandleGraphics.append({i, i, HandleKind::OutHandle, line, handle});
    }

    {
      auto* line = m_scene->addLine(QLineF(s.p1, s.c2), QPen(Qt::gray, 1, Qt::DashLine));

      auto* handle = new ControlHandleItem(i + 1, HandleKind::InHandle);
      handle->setPos(s.c2);
      m_scene->addItem(handle);

      connect(handle, &ControlHandleItem::moved, this, &PenStrokeEditor::controlHandleMoved);

      m_controlHandleGraphics.append({i, i + 1, HandleKind::InHandle, line, handle});
    }
  }
}
void PenStrokeEditor::updateControlHandles() {
  if (m_controlHandleGraphics.size() != m_segments.size() * 2) {
    rebuildControlHandles();
    return;
  }

  for (ControlHandleGraphics& g : m_controlHandleGraphics) {
    if (g.segmentIndex < 0 || g.segmentIndex >= m_segments.size())
      continue;

    const CubicSegment& s = m_segments[g.segmentIndex];

    g.handle->blockSignals(true);

    if (g.kind == HandleKind::OutHandle) {
      g.line->setLine(QLineF(s.p0, s.c1));

      // if (!g.handle->isUnderMouse())
      if (g.handle->pos() != s.c1)
        g.handle->setPos(s.c1);
    } else {
      g.line->setLine(QLineF(s.p1, s.c2));

      // if (!g.handle->isUnderMouse())
      if (g.handle->pos() != s.c2)
        g.handle->setPos(s.c2);
    }
    g.handle->blockSignals(false);
  }
}
void PenStrokeEditor::controlHandleMoved(int knotIndex, HandleKind kind, QPointF scenePos) {
  if (knotIndex < 0 || knotIndex >= m_knots.size())
    return;

  Knot& k = m_knots[knotIndex];

  const bool control = QApplication::keyboardModifiers() & Qt::ControlModifier;
  const bool alt = QApplication::keyboardModifiers() & Qt::AltModifier;

  if (control) {
    k.continuity = KnotContinuity::Corner;
  } else if (alt) {
    k.continuity = KnotContinuity::Smooth;
  }

  QPointF v;
  if (kind == HandleKind::OutHandle)
    v = scenePos - k.pos;
  else
    v = k.pos - scenePos;

  double len = std::hypot(v.x(), v.y());

  if (len < 1e-6)
    return;

  double dirDeg = normalizeDeg(qRadiansToDegrees(std::atan2(v.y(), v.x())));

  auto& controlOffset = kind == HandleKind::OutHandle ? k.outControl : k.inControl;
  if (controlOffset) {
    controlOffset = scenePos - k.pos;
    auto& opposite = kind == HandleKind::OutHandle ? k.inControl : k.outControl;
    if (opposite && k.continuity == KnotContinuity::Smooth)
      opposite = -*controlOffset * (std::hypot(opposite->x(), opposite->y()) / len);
    rebuild(false);
    return;
  }

  if (kind == HandleKind::OutHandle) {
    k.outDirDeg = dirDeg;
    if (k.continuity == KnotContinuity::Smooth)
      k.inDirDeg = dirDeg;
    // updateRightTensionFromHandle(knotIndex, len);

  } else {
    k.inDirDeg = dirDeg;
    if (k.continuity == KnotContinuity::Smooth)
      k.outDirDeg = dirDeg;
    //  updateLeftTensionFromHandle(knotIndex, len);
  }

  rebuild(false);
}
void PenStrokeEditor::updateRightTensionFromHandle(int knotIndex, double handleLength) {
  if (knotIndex < 0 || knotIndex + 1 >= m_knots.size())
    return;

  const QPointF p0 = m_knots[knotIndex].pos;
  const QPointF p1 = m_knots[knotIndex + 1].pos;

  double chord = QLineF(p0, p1).length();

  if (chord < 1e-6 || handleLength < 1e-6)
    return;

  double t = chord / (3.0 * handleLength);

  m_knots[knotIndex].rightTension = clampTension(t);
}
void PenStrokeEditor::updateLeftTensionFromHandle(int knotIndex, double handleLength) {
  if (knotIndex <= 0 || knotIndex >= m_knots.size())
    return;

  const QPointF p0 = m_knots[knotIndex - 1].pos;
  const QPointF p1 = m_knots[knotIndex].pos;

  double chord = QLineF(p0, p1).length();

  if (chord < 1e-6 || handleLength < 1e-6)
    return;

  double t = chord / (3.0 * handleLength);

  m_knots[knotIndex].leftTension = clampTension(t);
}
void PenStrokeEditor::penParamsChanged(int index, PenShapeParams params) {
  if (index < 0 || index >= m_knots.size())
    return;

  Knot& k = m_knots[index];

  k.penParams = params;
  if (m_mode == Mode::Raster)
    updateRasterInk();
  else
    rebuild(false);
}
}  // namespace nibenvelope
