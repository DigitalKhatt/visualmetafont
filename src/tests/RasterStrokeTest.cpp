#include "nibenvelope.h"
#include "glyphwindow.h"
#include "glyph.hpp"
#include <QtTest/QTest>
#include <exception>
#include <iostream>
#include <stdexcept>

namespace {
using namespace nibenvelope;

void require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}

Knot knot(QPointF pos, double angle, PenShapeParams pen = {40, 8, 0}) {
  Knot k;
  k.pos = pos;
  k.penParams = pen;
  k.penAngle = angle;
  return k;
}

CubicSegment straight(QPointF a, QPointF b) {
  return {a, a + (b - a) / 3, b - (b - a) / 3, b};
}

bool inkAt(const RasterStroke& stroke, QPointF pos) {
  const auto pixel = stroke.pixelToScene.inverted().map(pos);
  const int x = qFloor(pixel.x()), y = qFloor(pixel.y());
  return stroke.coverage.valid(x, y) && stroke.coverage.constScanLine(y)[x] >= 128;
}

int rings(const QPainterPath& outline) {
  int count = 0;
  for (int i = 0; i < outline.elementCount(); ++i)
    if (outline.elementAt(i).isMoveTo()) ++count;
  return count;
}

void checkGeometry() {
  const auto a = knot({15, -60}, 0);
  const auto b = knot({95, -60}, 0);
  require(sweepNib({}, {}).coverage.isNull(), "Empty input has no ink");
  require(sweepNib({a, b}, {}).coverage.isNull(), "An unsolved trajectory has no ink");
  const auto stamp = sweepNib({a}, {});
  require(inkAt(stamp, a.pos + QPointF(18, 2)) && !inkAt(stamp, a.pos + QPointF(0, 6)),
          "One knot produces its oriented nib footprint");
  const auto stroke = sweepNib({a, b}, {straight(a.pos, b.pos)});
  require(stroke.steps == std::vector<double>({0, 1}), "Straight translation needs just entry and lift");
  const auto fitted = stroke.pixelToScene.map(fitInkContours(stroke.coverage, .75));
  require(rings(fitted) == 1 && fitted.contains({55, -60}), "A straight sweep connects both nib caps");
  const QRectF bounds = fitted.boundingRect();
  require(qAbs(bounds.left() + 5) < 1 && qAbs(bounds.right() - 115) < 1 &&
              qAbs(bounds.top() + 64) < 1 && qAbs(bounds.bottom() + 56) < 1,
          "A fitted fixed-width rectangular sweep has the expected scene coordinates");

  const auto rotate = sweepNib({a, knot(a.pos, 90)}, {straight(a.pos, a.pos)});
  require(inkAt(rotate, a.pos + QPointF(12, 12)) && !inkAt(rotate, a.pos + QPointF(14, -14)),
          "Rotation deposits ink between endpoint orientations, including a turn in place");
  require(rotate.steps.size() > 2, "A stationary center still needs intermediate poses when the nib turns");
  const auto wrap = sweepNib({knot(a.pos, 170), knot(a.pos, -170)}, {straight(a.pos, a.pos)});
  require(!inkAt(wrap, a.pos + QPointF(0, 13)), "Angle interpolation crosses the 180 degree boundary locally");
  const auto widening = sweepNib({knot(a.pos, 0, {8, 4, 0}), knot(b.pos, 0, {8, 28, 0})}, {straight(a.pos, b.pos)});
  require(!inkAt(widening, a.pos + QPointF(6, 8)) && inkAt(widening, b.pos + QPointF(-6, 10)) &&
              inkAt(widening, (a.pos + b.pos) / 2 + QPointF(0, 6)),
          "Nib size changes along the stroke");

  const CubicSegment accelerating{{0, 0}, {0, 0}, {0, 0}, {80, 0}};
  const auto last = straight({80, 0}, {100, 0});
  const auto collinear = sweepNib({knot({0, 0}, 0), knot({80, 0}, 0), knot({100, 0}, 0)}, {accelerating, last});
  require(collinear.steps == std::vector<double>({0, 2}), "An unnecessary source knot costs no sweep steps");
  const auto corner = sweepNib({knot({0, 0}, 0), knot({32, 0}, 0), knot({32, 320}, 0)},
                               {straight({0, 0}, {32, 0}), straight({32, 0}, {32, 320})});
  require(corner.steps.size() == 3 && corner.steps[1] >= 1 && (corner.steps[1] - 1) * 320 <= .1,
          "Two steps reproduce a sharp corner within tolerance even when their endpoints cross the source knot");
  const StrokeRotation rotation({accelerating, last}, 80, 64);
  require(qAbs(rotation.at(0, accelerating, .5) - 78.4) < .001 &&
              qAbs(rotation.atKnot(1) - 67.2) < .001 && qAbs(rotation.at(1, last, 1) - 64) < .001,
          "Linear rotation follows distance within each cubic and across unequal segments");
  const StrokeRotation inPlace({straight(a.pos, a.pos)}, 170, -170);
  require(qAbs(inPlace.at(0, straight(a.pos, a.pos), .5) - 180) < .001,
          "A stationary nib rotates through the short arc between its endpoint angles");
  const StrokeRotation halfTurn({straight(a.pos, b.pos)}, 0, 180);
  require(qAbs(halfTurn.at(0, straight(a.pos, b.pos), .5) + 90) < .001,
          "The editor follows the MetaPost direction convention for an exact half turn");
  QPainterPath oval;
  oval.addEllipse(QRectF(-.5, -.5, 1, 1));
  const auto ovalImprint = sweepNib({a}, {}, oval);
  require(inkAt(ovalImprint, a.pos) && !inkAt(ovalImprint, a.pos + QPointF(18, 3)) &&
              inkAt(stamp, a.pos + QPointF(18, 3)), "The supplied nib profile determines the deposited ink");
  // For this quadratic the midpoint error is exactly 20 h² font units on any
  // interval of width h. Seven steps are necessary and sufficient at 0.5.
  const CubicSegment parabola{{0, 0}, {100./3, 80./3}, {200./3, 80./3}, {100, 0}};
  const QVector<Knot> horizontal{knot(parabola.p0, 0), knot(parabola.p1, 0)};
  const auto optimum = sweepNib(horizontal, {parabola}, {}, nullptr, .5);
  require(optimum.steps.size() == 8, "The sampler reaches the analytical minimum on a quadratic");
  const CubicSegment inflection{{0, 0}, {30, 45}, {70, -45}, {100, 0}};
  const auto adaptive = sweepNib(horizontal, {inflection}, {}, nullptr, .1);
  const auto coarse = sweepNib(horizontal, {inflection}, {}, nullptr, .5);
  require(adaptive.steps.size() > coarse.steps.size() && adaptive.steps.size() > 3,
          "Tightening the tolerance refines an S curve whose midpoint lies on its chord");
  double minStep = 1, maxStep = 0;
  for (size_t i = 1; i < adaptive.steps.size(); ++i) {
    const double a = adaptive.steps[i-1], b = adaptive.steps[i];
    // The final interval can stop early at the endpoint.
    if (i + 1 < adaptive.steps.size()) {
      minStep = std::min(minStep, b - a);
      maxStep = std::max(maxStep, b - a);
    }
    for (int j = 1; j < 64; ++j) {
      const double f = j / 64.;
      const QPointF difference = inflection.at(std::lerp(a, b, f)) - ((1-f)*inflection.at(a) + f*inflection.at(b));
      require(std::hypot(difference.x(), difference.y()) <= .100001, "The full span stays inside the requested tolerance");
    }
  }
  require(maxStep > 1.6 * minStep, "The spacing responds to local curvature");
  const auto square = knot(a.pos, 0, {80, 12, 0}), rounded = knot(b.pos, 0, {80, 24, 18});
  const auto half = knot((a.pos + b.pos) / 2, 0, {80, 18, 9});
  const auto changing = sweepNib({square, rounded}, {straight(a.pos, b.pos)});
  const auto split = sweepNib({square, half, rounded}, {straight(a.pos, half.pos), straight(half.pos, b.pos)});
  require(changing.coverage == split.coverage, "The sweep samples the point where the nib corner reaches half its height");

  const CubicSegment curve{a.pos, a.pos + QPointF(0, 64), b.pos + QPointF(0, 64), b.pos};
  const auto curved = sweepNib({a, knot(b.pos, 90)}, {curve});
  require(inkAt(curved, curve.at(.5)) && !inkAt(curved, (a.pos + b.pos) / 2), "Ink follows the cubic centerline");
  const auto path = fitInkContours(curved.coverage, .75);
  QImage filled(curved.coverage.size(), QImage::Format_Grayscale8);
  filled.fill(0);
  QPainter painter(&filled);
  painter.fillPath(path, Qt::white);
  painter.end();
  int ink = 0, mismatch = 0;
  for (int y = 0; y < filled.height(); ++y) {
    for (int x = 0; x < filled.width(); ++x) {
      const bool covered = curved.coverage.constScanLine(y)[x] >= 128;
      ink += covered;
      mismatch += covered != (filled.constScanLine(y)[x] >= 128);
    }
  }
  require(ink > 0 && mismatch < .02 * ink, "The cubic outline reproduces the curved raster within 2% of its ink area");
  require(path.elementCount() > 4 && fitInkContours(curved.coverage, 3).elementCount() < path.elementCount(),
          "Relaxing the least-squares tolerance reduces cubic count");

  QImage mask(55, 35, QImage::Format_Grayscale8);
  mask.fill(0);
  QPainter blocks(&mask);
  blocks.fillRect(QRect(0, 2, 30, 30), Qt::white);
  blocks.fillRect(QRect(6, 8, 15, 12), Qt::black);
  blocks.fillRect(QRect(38, 12, 9, 9), Qt::white);
  blocks.end();
  auto topology = fitInkContours(mask, .75);
  require(rings(topology) == 3 && topology.contains({2, 8}) && !topology.contains({12, 12}) &&
              topology.contains({42, 16}),
          "Contour tracing preserves holes, disconnected ink and image boundaries");
  topology.setFillRule(Qt::WindingFill);
  require(!topology.contains({12, 12}), "Hole winding opposes exterior winding");
  const QVector<Knot> loop{knot({0, 0}, 0, {8, 8, 4}), knot({0, 60}, 0, {8, 8, 4}), knot({70, 60}, 0, {8, 8, 4}),
                           knot({70, 0}, 0, {8, 8, 4}), knot({0, 0}, 0, {8, 8, 4})};
  std::vector<CubicSegment> sides;
  for (int i = 1; i < loop.size(); ++i) sides.push_back(straight(loop[i - 1].pos, loop[i].pos));
  const auto ringInk = sweepNib(loop, sides);
  const auto ringFit = ringInk.pixelToScene.map(fitInkContours(ringInk.coverage, .75));
  require(rings(ringFit) == 2 && ringFit.contains({0, 30}) && !ringFit.contains({35, 30}),
          "Sweeping a closed trajectory leaves the counter open");
  mask = QImage(2, 2, QImage::Format_Grayscale8);
  mask.fill(0);
  mask.scanLine(0)[0] = mask.scanLine(1)[1] = 255;
  require(rings(fitInkContours(mask, .75)) == 2, "Diagonal contact keeps both ink islands at a tied saddle");
  mask.scanLine(0)[1] = mask.scanLine(1)[0] = 120;
  require(rings(fitInkContours(mask, .75)) == 1, "Coverage resolves a diagonal saddle with a connected interior");

  const auto far = knot({17000, -60}, 0, {60, 50, 8});
  const auto longStroke = sweepNib({a, far}, {straight(a.pos, far.pos)});
  require(longStroke.coverage.width() <= 1536 && inkAt(longStroke, (a.pos + far.pos) / 2),
          "Large strokes bound raster memory and still connect their endpoints");
}

template <typename Item>
Item* findItem(QGraphicsScene* scene) {
  for (auto* item : scene->items())
    if (auto* match = dynamic_cast<Item*>(item)) return match;
  return nullptr;
}

void shiftClick(StrokeGraphicsView* view, QPointF pos) {
  const auto pixel = view->mapFromScene(pos);
  require(view->viewport()->rect().contains(pixel), "The knot is in view");
  QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::ShiftModifier, pixel);
}

void checkWidget(Font& font, QDialog& dialog, const QString& preview) {
  auto* view = dialog.findChild<StrokeGraphicsView*>();
  require(view, "The toolbar opens the stroke drawing surface");
  auto* scene = view->scene();
  auto* image = findItem<QGraphicsPixmapItem>(scene);
  auto* fit = findItem<EnvelopeItem>(scene);
  require(image && !image->pixmap().isNull() && fit && !fit->path().isEmpty(), "A single nib shows ink and fitted outline");

  auto* first = findItem<nibenvelope::KnotItem>(scene);
  const auto start = first->pos();
  const auto initial = fit->path();
  view->setSceneRect(QRectF(start - QPointF(565, 328), QSizeF(870, 600)));
  view->centerOn(start - QPointF(150, 25));
  shiftClick(view, start + QPointF(-95, -108));
  shiftClick(view, start + QPointF(-255, -103));
  shiftClick(view, start + QPointF(-340, 38));
  require(fit->path().boundingRect().width() > 300 && image->pixmap().width() > 500, "Shift-click sweeps an editable multi-knot stroke");
  nibenvelope::KnotItem* middle = nullptr;
  for (auto* item : scene->items()) {
    auto* k = dynamic_cast<nibenvelope::KnotItem*>(item);
    if (k && k->index() == 1) middle = k;
  }
  require(middle, "The middle knot is editable");
  auto* linear = dialog.findChild<QCheckBox*>("linearNibRotation");
  require(linear && linear->isChecked(), "New strokes interpolate their endpoint angles by distance");
  require(!middle->childItems().first()->isVisible(), "Intermediate angles follow the endpoints in linear mode");
  linear->setChecked(false);
  const auto beforeRotation = fit->path();
  const auto inkBeforeRotation = image->pixmap().toImage();
  auto* angle = middle->childItems().first();
  KnobItem* knob = nullptr;
  for (auto* item : angle->childItems())
    if (auto* k = dynamic_cast<KnobItem*>(item)) knob = k;
  require(knob, "The middle knot has a rotation knob");
  const auto rotationStart = view->mapFromScene(knob->scenePos());
  const auto rotationEnd = view->mapFromScene(angle->mapToScene(QPointF(53, 12)));
  QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, rotationStart);
  QMouseEvent rotation(QEvent::MouseMove, rotationEnd, view->viewport()->mapToGlobal(rotationEnd),
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(view->viewport(), &rotation);
  QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, rotationEnd);
  require(fit->path() != beforeRotation && image->pixmap().toImage() != inkBeforeRotation,
          "Moving the angle knob changes both the ink and the fitted outline");
  auto* tangent = findItem<ControlHandleItem>(scene);
  require(tangent, "MetaPost solved the centerline controls");
  const auto beforeTangent = fit->path();
  tangent->setPos(tangent->pos() + QPointF(-15, 24));
  require(fit->path() != beforeTangent, "Dragging a tangent re-solves the centerline and updates the fit");
  auto* pen = findItem<PenItem>(scene);
  PenHandleItem* width = nullptr;
  for (auto* item : pen->childItems()) {
    if (auto* h = dynamic_cast<PenHandleItem*>(item); h && h->pen().color() == Qt::green) width = h;
  }
  require(width, "Nib width handle is available");
  const auto beforeResize = fit->path();
  width->setPos(width->pos() + QPointF(-12, 0));
  require(fit->path() != beforeResize, "Resizing the nib updates the fitted stroke");

  auto* mode = dialog.findChild<QComboBox*>();
  auto* guides = dialog.findChild<QCheckBox*>("editingGuides");
  auto* tolerance = dialog.findChild<QDoubleSpinBox*>();
  auto* copy = dialog.findChild<QPushButton*>();
  require(mode && guides && tolerance && copy && copy->isEnabled(), "Raster controls are available");
  const auto initialZoom = view->transform();
  auto zoomButtons = dialog.findChildren<QToolButton*>();
  for (auto* zoom : zoomButtons)
    if (zoom->accessibleName() == "Zoom in") zoom->click();
  require(view->transform().m11() > initialZoom.m11(), "Zoom in to inspect individual raster pixels");
  for (auto* zoom : zoomButtons)
    if (zoom->accessibleName() == "Zoom out") zoom->click();
  require(view->transform() == initialZoom, "Zoom out restores the original scale");
  const auto pixels = image->pixmap().cacheKey();
  const auto fine = fit->path();
  tolerance->setValue(2.75);
  require(fit->path() != fine && image->pixmap().cacheKey() == pixels, "Fit tolerance refits the existing raster");
  tolerance->setValue(.75);
  mode->setCurrentIndex(1);
  require(image->isVisible() && !fit->isVisible(), "Raster-only view");
  mode->setCurrentIndex(2);
  guides->setChecked(false);
  require(!image->isVisible() && fit->isVisible() && !middle->isVisible(), "Fitted-only view can hide all guides");
  if (QGuiApplication::platformName() == "offscreen") {
    copy->click();
    const QString source = QApplication::clipboard()->text();
    require(source.contains("strokeContour[0] :=") && source.contains(".. controls") && source.contains(".. cycle;"),
            "Copy exports closed cubic MetaPost paths");
    font.executeMetaPost(("begingroup save strokeContour;\n" + source +
                          "if not cycle strokeContour[0]: errmessage \"open contour\"; fi endgroup;")
                             .toStdString());
  }
  mode->setCurrentIndex(0);
  guides->setChecked(true);
  if (!preview.isEmpty()) {
    view->fitInView(fit->path().boundingRect().adjusted(-70, -62, 70, 70), Qt::KeepAspectRatio);
    require(dialog.grab().save(preview), "Save raster editor preview");
    const auto outline = fit->path();
    int cubics = 0;
    for (int i = 0; i < outline.elementCount(); ++i)
      if (outline.elementAt(i).isCurveTo()) ++cubics;
    std::cout << "Preview contains " << cubics << " cubics in " << rings(outline) << " closed contour(s)\n";
  }
  scene->clearSelection();
  middle->setSelected(true);
  QTest::keyClick(view->viewport(), Qt::Key_Delete);
  require(fit->path() != fine && fit->path() != initial, "Deleting a knot rebuilds the remaining stroke");
  for (int last : {2, 1}) {
    for (auto* item : scene->items())
      if (auto* k = dynamic_cast<nibenvelope::KnotItem*>(item); k && k->index() == last) k->setSelected(true);
    QTest::keyClick(view->viewport(), Qt::Key_Delete);
  }
  require(!fit->path().isEmpty() && !findItem<ControlHandleItem>(scene), "Deleting back to a single stamp clears trajectory handles");
  if (QGuiApplication::platformName() == "offscreen") {
    view->centerOn(start - QPointF(110, 100));
    for (const QPointF offset : {QPointF(-220, 0), QPointF(-220, -200), QPointF(0, -200), QPointF()})
      shiftClick(view, start + offset);
    require(rings(fit->path()) == 2, "A loop in the editor produces an exterior and a counter");
    copy->click();
    const auto source = QApplication::clipboard()->text();
    require(source.count(".. cycle;") == 2, "Both copied contours close");
    font.executeMetaPost(("begingroup save strokeContour;\n" + source +
                          "if not (cycle strokeContour[0] and cycle strokeContour[1]): errmessage \"open contour\"; fi endgroup;")
                             .toStdString());
  }
}

template <typename Contains>
QPointF inkBoundary(const Contains& contains, QPointF outside, QPointF step) {
  for (int i = 0; i < 125; ++i) {
    QPointF inside = outside + step;
    if (contains(inside)) {
      for (int j = 0; j < 12; ++j) {
        const QPointF mid = (outside + inside) / 2;
        if (contains(mid)) inside = mid;
        else outside = mid;
      }
      return (outside + inside) / 2;
    }
    outside = inside;
  }
  throw std::runtime_error("Could not locate the Madinah shoulder boundary");
}

// On the manuscript's clockwise outer arc the ink reaches every chord between
// two boundary points. Measure any retreat perpendicular to the chord.
double largestInset(const QVector<QPointF>& arc) {
  double inset = 0;
  for (int span = 5; span < std::min(121, arc.size()); span += 3) {
    for (int i = 0; i + span < arc.size(); ++i) {
      const auto chord = arc[i + span] - arc[i];
      const auto length = std::hypot(chord.x(), chord.y());
      for (double fraction : {.2, .35, .5, .65, .8}) {
        const auto v = arc[i + qRound(span * fraction)] - arc[i];
        inset = std::max(inset, (chord.y() * v.x() - chord.x() * v.y()) / length);
      }
    }
  }
  return inset;
}

template <typename Contains>
double checkShoulderCurves(const Contains& contains, const char* surface) {
  QVector<QPointF> crown, upper, lower, inner;
  for (int x = 673; x <= 749; ++x)
    crown << inkBoundary(contains, {double(x), 378}, {0, -3});
  for (int y = 343; y >= 27; --y) {
    const auto p = inkBoundary(contains, {797, double(y)}, {-3, 0});
    if (y >= 185) upper << p;
    if (y <= 194) lower << p;
  }
  const auto check = [&](const char* location, double dent) {
    if (dent > .40)
      throw std::runtime_error(QString("%1 has a %2 font-unit hollow %3").arg(surface).arg(dent).arg(location).toStdString());
  };
  check("between the crown and the rightmost point", std::max(largestInset(crown), largestInset(upper)));
  check("where the outer shoulder enters the bowl", largestInset(lower));
  for (int y = 140; y <= 185; ++y)
    inner << inkBoundary(contains, {680, double(y)}, {2, 0});
  double turn = 0;
  for (int i = 4; i + 4 < inner.size(); ++i) {
    const auto a = inner[i] - inner[i - 4], b = inner[i + 4] - inner[i];
    turn = std::max(turn, qRadiansToDegrees(std::atan2(a.x() * b.y() - a.y() * b.x(), QPointF::dotProduct(a, b))));
  }
  return turn;
}

void checkSavedStroke(Glyph* glyph, const QString& preview) {
  GlyphWindow window(glyph);
  auto* button = window.findChild<QPushButton*>("rasterPenStrokeEditorButton");
  require(button && button->isEnabled(), "The pen study can open its raster editor");
  const auto* edge = glyph->getEdge();
  if (!edge) throw std::runtime_error(glyph->getLog().toStdString());
  const auto reference = Glyph::getPath(edge);
  auto* beh = glyph->font->glyphperName.value("behshape.isol");
  require(beh, "The pen study has its manuscript reference");
  const auto manuscript = Glyph::getPath(beh->getEdge());
  const auto pictures = glyph->renderedPictures();
  const auto trajectory = Glyph::getPath(pictures ? pictures->picture("rasterTrajectory") : nullptr);
  require(!trajectory.isEmpty(), "The study exposes its editable pen trajectory");
  const auto nib = Glyph::getPath(pictures->picture("rasterNib"));
  require(nib.elementCount() == 13 && qAbs(nib.boundingRect().width() - 92) < .01 &&
              qAbs(nib.boundingRect().height() - 18) < .01, "The study uses the original four-cubic Khatt qalam");
  double furthestTurn = trajectory.angleAtPercent(0);
  require(furthestTurn > 0 && furthestTurn < 90, "The pen enters the shoulder down and to the right");
  for (int step = 1; step <= 600; ++step) {
    const auto t = step / 600.0;
    if (trajectory.pointAtPercent(t).y() < 70) break;
    const auto heading = trajectory.angleAtPercent(t);
    require(heading >= furthestTurn - .1, "The pen must turn continuously into the bowl without steering back");
    furthestTurn = std::max(furthestTurn, heading);
  }
  require(furthestTurn > 140 && furthestTurn < 180, "The pen leaves the shoulder down and to the left");
  require(rings(reference) == 1, "The saved pen study draws one outer contour");
  for (int i = 1; i < reference.elementCount(); i += 3)
    require(reference.elementAt(i).type == QPainterPath::CurveToElement, "The outer contour consists of cubic curves");
  std::exception_ptr failure;
  QTimer::singleShot(0, [&] {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    try {
      require(dialog, "Open saved stroke dialog");
      auto* view = dialog->findChild<StrokeGraphicsView*>();
      auto* fit = findItem<EnvelopeItem>(view->scene());
      auto* control = findItem<ControlHandleItem>(view->scene());
      require(control && fit && fit->path().boundingRect().width() > 700, "Reopen the saved centerline and fitted bowl");
      auto* raster = findItem<QGraphicsPixmapItem>(view->scene());
      require(raster && !raster->pixmap().isNull(), "Open the deposited ink at the shoulder");
      const auto pixels = raster->pixmap().toImage();
      const auto rasterContains = [&](QPointF point) {
        const auto local = raster->mapFromScene(point) - QPointF(.5, .5);
        const int x = qFloor(local.x()), y = qFloor(local.y());
        const auto alpha = [&](int i, int j) { return pixels.valid(i, j) ? double(qAlpha(pixels.pixel(i, j))) : 0.; };
        const double f = local.x() - x;
        return std::lerp(std::lerp(alpha(x, y), alpha(x + 1, y), f),
                         std::lerp(alpha(x, y + 1), alpha(x + 1, y + 1), f), local.y() - y) >= 127.5;
      };
      const double manuscriptTurn = checkShoulderCurves([&](QPointF p) { return manuscript.contains(p); }, "Manuscript");
      const double nativeTurn = checkShoulderCurves([&](QPointF p) { return reference.contains(p); }, "Saved contour");
      const double fittedTurn = checkShoulderCurves([&](QPointF p) { return fit->path().contains(p); }, "Fitted contour");
      const double rawTurn = checkShoulderCurves(rasterContains, "Deposited ink");
      if (std::max({nativeTurn, fittedTurn, rawTurn}) > manuscriptTurn + 8)
        throw std::runtime_error(QString("Inner shoulder turn in degrees, manuscript %1, saved %2, fitted %3, ink %4")
                                     .arg(manuscriptTurn).arg(nativeTurn).arg(fittedTurn).arg(rawTurn).toStdString());
      auto* linear = dialog->findChild<QCheckBox*>("linearNibRotation");
      auto* tolerance = dialog->findChild<QDoubleSpinBox*>("sweepTolerance");
      auto* steps = dialog->findChild<QCheckBox*>("showSweepSteps");
      require(linear && linear->isChecked() && steps && tolerance, "The study opens with distance-linear rotation and adaptive sweep controls");
      const auto* first = pictures->picture("rasterTrajectory")->body()->path;
      const auto* last = first;
      while (last->next != first) last = last->next;
      const QPointF final(last->x_coord, last->y_coord);
      const auto direction = final - QPointF(last->left_x, last->left_y);
      QTransform endPose;
      endPose.translate(final.x(), final.y());
      endPose.rotate(64);
      const auto imprint = endPose.map(nib.translated(-nib.boundingRect().center()));
      int exposed = 0;
      for (int i = 1; i < 100; ++i) {
        const double t = i / 100.;
        const QPointF tangent = imprint.pointAtPercent(t + .0001) - imprint.pointAtPercent(t - .0001);
        const QPointF normal = QPointF(tangent.y(), -tangent.x()) / std::hypot(tangent.x(), tangent.y());
        if (QPointF::dotProduct(normal, direction) < .5 * std::hypot(direction.x(), direction.y())) continue;
        const auto inside = imprint.pointAtPercent(t) - 1.2 * normal, outside = imprint.pointAtPercent(t) + 1.2 * normal;
        require(rasterContains(inside) && fit->path().contains(inside) && reference.contains(inside) &&
                    !rasterContains(outside) && !fit->path().contains(outside) && !reference.contains(outside),
                "The left terminal follows the exposed rounded end of the final 64-degree nib");
        ++exposed;
      }
      require(exposed > 10, "The terminal test covers an arc of the nib");
      int handles = 0;
      for (auto* item : view->scene()->items())
        if (dynamic_cast<PenAngleHandleItem*>(item) && item->isVisible()) ++handles;
      require(handles == 2, "Only the two endpoint angles are independently editable in linear rotation");
      const auto countText = steps->text();
      steps->setChecked(true);
      tolerance->setValue(.5);
      require(steps->text() != countText, "The editor recomputes step positions when the sweep tolerance changes");
      tolerance->setValue(defaultSweepTolerance);
      steps->setChecked(false);
      for (qreal y = 140; y <= 186; y += .5) {
        for (qreal x = 712; x < 754; x += .25) {
          if (!manuscript.contains({x, y})) continue;
          const QPointF inside(x + 1.25, y);
          require(rasterContains(inside) && fit->path().contains(inside) && reference.contains(inside),
                  "The uninterrupted stroke covers the inner shoulder before and after fitting");
          break;
        }
      }
      const auto startX = manuscript.boundingRect().right() + 1;
      for (qreal y = 115; y <= 229; y += .5) {
        qreal right = startX;
        while (right > 754 && !manuscript.contains({right, y})) right -= .25;
        require(right > 754, "The manuscript has an outer shoulder at this height");
        const QPointF inside(right - 1.25, y), outside(right + 1.25, y);
        require(rasterContains(inside) && fit->path().contains(inside) && reference.contains(inside) &&
                    !rasterContains(outside) && !fit->path().contains(outside) && !reference.contains(outside),
                "The deposited ink and its fitted contours follow the outer shoulder");
      }
      QImage model(850, 480, QImage::Format_Grayscale8), shape(model.size(), model.format());
      const auto paint = [](QImage& mask, const QPainterPath& path) {
        mask.fill(0);
        QPainter p(&mask);
        p.translate(20, 65);
        p.fillPath(path, Qt::white);
      };
      paint(model, fit->path());
      paint(shape, reference);
      int ink = 0, mismatch = 0;
      for (int y = 0; y < model.height(); ++y)
        for (int x = 0; x < model.width(); ++x) {
          ink += shape.constScanLine(y)[x] != 0;
          mismatch += model.constScanLine(y)[x] != shape.constScanLine(y)[x];
        }
      require(ink > 0 && mismatch < .012 * ink, "The raster reconstruction agrees with the glyph's native pen sweep");
      if (!preview.isEmpty()) {
        view->fitInView(fit->path().boundingRect().adjusted(-65, -60, 65, 65), Qt::KeepAspectRatio);
        require(dialog->grab().save(QFileInfo(preview).dir().filePath(glyph->name() + ".png")), "Save the ready-to-edit pen study");
        if (QGuiApplication::platformName() == "offscreen") {
          dialog->findChild<QPushButton*>()->click();
          QFile mp(QFileInfo(preview).dir().filePath(glyph->name() + "-contour.mp"));
          require(mp.open(QIODevice::WriteOnly), "Save the fitted MetaPost contour");
          const auto source = QApplication::clipboard()->text();
          require(source.contains(".. cycle;"), "The saved model exports a closed cubic contour");
          glyph->font->executeMetaPost(("begingroup save strokeContour;\n" + source +
                                        "if not cycle strokeContour[0]: errmessage \"open fitted bowl\"; fi endgroup;")
                                           .toStdString());
          mp.write(source.toUtf8());
        }
      }
      const auto before = fit->path();
      control->setPos(control->pos() + QPointF(15, -20));
      require(fit->path() != before, "The saved cubic's handles update the pen sweep");
    } catch (...) {
      failure = std::current_exception();
    }
    if (dialog) dialog->accept();
  });
  button->click();
  if (failure) std::rethrow_exception(failure);
}

void checkProject(const QString& project, const QString& preview) {
  Font font;
  if (!font.loadFile(project)) throw std::runtime_error((project + " " + font.projectError).toStdString());
  QApplication::restoreOverrideCursor();
  auto* glyph = font.glyphperName.value("qaf.isol", font.glyphs.value(0));
  require(glyph, "The project contains an editable glyph");
  GlyphWindow window(glyph);
  auto* original = window.findChild<QPushButton*>("penStrokeEditorButton");
  auto* raster = window.findChild<QPushButton*>("rasterPenStrokeEditorButton");
  require(original && raster && raster->isEnabled() && original->isEnabled() == font.supportsPenStrokes(),
          "The raster editor is available independently of the macro-based editor");
  window.show();
  QApplication::processEvents();
  require(!original->isVisible() && !raster->isVisible(), "Both pen stroke buttons are hidden from the glyph toolbar");
  if (QFileInfo(project).baseName() == "madina") require(!original->isEnabled(), "Madina has no plain_ex pen macros");
  const auto glyphSource = glyph->source();
  const auto captures = font.pictureNames;
  const bool modified = window.isWindowModified();
  std::exception_ptr failure;
  QTimer::singleShot(0, [&] {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    try {
      require(dialog, "The raster toolbar button opens a dialog");
      checkWidget(font, *dialog, preview);
    } catch (...) {
      failure = std::current_exception();
    }
    if (dialog) dialog->accept();
  });
  raster->click();
  if (failure) std::rethrow_exception(failure);
  if (font.supportsPenStrokes()) {
    QTimer::singleShot(0, [&] {
      auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      try {
        require(dlg, "The macro-based editor also opens on this font");
        auto* view = dlg->findChild<StrokeGraphicsView*>();
        require(view && !findItem<QGraphicsPixmapItem>(view->scene()), "The original editor retains its vector envelope");
        auto* k = findItem<nibenvelope::KnotItem>(view->scene());
        shiftClick(view, k->pos() + QPointF(-120, -50));
        auto* envelope = findItem<EnvelopeItem>(view->scene());
        require(envelope && envelope->path().boundingRect().width() > 100, "The original pen macros still draw a stroke");
      } catch (...) {
        failure = std::current_exception();
      }
      if (dlg) dlg->accept();
    });
    original->click();
    if (failure) std::rethrow_exception(failure);
  }
  require(font.pictureNames == captures, "Editing a scratch stroke preserves picture capture settings");
  require(glyph->source() == glyphSource, "Editing a scratch stroke preserves the open glyph source");
  require(window.isWindowModified() == modified, "Editing a scratch stroke preserves the open glyph's modified state");
  if (auto* study = font.glyphperName.value("penstudy.behisol")) checkSavedStroke(study, preview);
}
}  // namespace

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  try {
    if (argc > 1)
      checkProject(QString::fromLocal8Bit(argv[1]), argc > 2 ? QString::fromLocal8Bit(argv[2]) : QString());
    else
      checkGeometry();
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
