#include "penstrokegeometry.h"

#include <QPainter>
#include <QPolygonF>
#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace nibenvelope {
namespace {

double length(QPointF p) { return std::hypot(p.x(), p.y()); }
QPointF velocity(const CubicSegment& c, double t) {
  const double s = 1 - t;
  return 3 * (s * s * (c.c1 - c.p0) + 2 * s * t * (c.c2 - c.c1) + t * t * (c.p1 - c.c2));
}

double arcLengthTo(const CubicSegment& curve, double t) {
  // Integrate the speed directly so the endpoint angle and intermediate poses
  // use the same arc length even on a cubic with a stationary point.
  const auto quadrature = [&](double a, double b) {
    const double mid = (a + b) / 2, half = (b - a) / 2;
    const auto pair = [&](double offset) {
      return length(velocity(curve, mid - half * offset)) + length(velocity(curve, mid + half * offset));
    };
    return half * (.5688888888888889 * length(velocity(curve, mid)) +
                   .4786286704993665 * pair(.5384693101056831) + .2369268850561891 * pair(.9061798459386640));
  };
  const auto integrate = [&](auto&& self, double a, double b, double whole, int depth) -> double {
    const double mid = (a + b) / 2, left = quadrature(a, mid), right = quadrature(mid, b);
    if (depth == 16 || std::abs(left + right - whole) <= 1e-10 * (1 + whole)) return left + right;
    return self(self, a, mid, left, depth + 1) + self(self, mid, b, right, depth + 1);
  };
  return integrate(integrate, 0, t, quadrature(0, t), 0);
}

QPointF unit(QPointF p) {
  const double n = length(p);
  return n > 0 ? p / n : QPointF();
}

// All poses have corresponding vertices, including where a corner becomes square.
QPolygonF nibAt(QPointF center, const PenShapeParams& shape, double scale, double angle,
                const QVector<QPointF>& quarterCircle, const QPolygonF& profile) {
  const double w = shape.width * scale / 2, h = shape.height * scale / 2;
  const double rx = std::min(shape.radius * scale, w), ry = std::min(shape.radius * scale, h);
  QTransform pose;
  pose.translate(center.x(), center.y());
  pose.rotateRadians(angle);
  if (!profile.isEmpty()) {
    pose.scale(2 * w, 2 * h);
    return pose.map(profile);
  }
  QPolygonF pen;
  pen.reserve(4 * quarterCircle.size());
  for (int corner = 0; corner < 4; ++corner) {
    const double x = corner == 0 || corner == 3 ? w - rx : rx - w;
    const double y = corner < 2 ? h - ry : ry - h;
    for (auto d : quarterCircle) {
      if (corner % 2) d = QPointF(-d.y(), d.x());
      if (corner >= 2) d = -d;
      pen << pose.map(QPointF(x + rx * d.x(), y + ry * d.y()));
    }
  }
  return pen;
}

double cross(QPointF a, QPointF b) { return a.x() * b.y() - a.y() * b.x(); }

void sweepEdge(QPainter& painter, QPointF a, QPointF b, QPointF c, QPointF d) {
  const QPointF edge = b - a, motion = d - a, twist = (c - d) - edge;
  const double base = cross(edge, motion), alongEdge = cross(edge, twist), alongTime = cross(twist, motion);
  const QPointF square[] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
  const double jac[] = {base, base + alongEdge, base + alongEdge + alongTime, base + alongTime};
  const auto [lo, hi] = std::minmax_element(std::begin(jac), std::end(jac));
  if (*lo >= 0 || *hi <= 0) {
    const QPointF strip[] = {a, b, c, d};
    painter.drawPolygon(strip, 4);
    return;
  }
  // At grazing contact, the moving edge can fold back through its own strip.
  // The fold is a straight line in (edge position, time), hence a quadratic in
  // the drawing. Paint both sides to include the ink beyond the four corners.
  const auto map = [&](QPointF uv) { return a + uv.x() * edge + uv.y() * motion + (uv.x() * uv.y()) * twist; };
  for (const int side : {-1, 1}) {
    QVector<QPointF> patch;
    for (int i = 0, j = 3; i < 4; j = i++) {
      if ((jac[i] > 0 && jac[j] < 0) || (jac[i] < 0 && jac[j] > 0))
        patch << square[j] + (jac[j] / (jac[j] - jac[i])) * (square[i] - square[j]);
      if (side * jac[i] >= 0) patch << square[i];
    }
    QPainterPath shape(map(patch.back()));
    QPointF start = patch.back();
    for (const auto end : patch) {
      if (start.x() == end.x() || start.y() == end.y()) shape.lineTo(map(end));
      else shape.quadTo(2 * map((start + end) / 2) - (map(start) + map(end)) / 2, map(end));
      start = end;
    }
    painter.drawPath(shape);
  }
}

void sweepBetween(QPainter& painter, const QPolygonF& previous, const QPolygonF& next) {
  for (int i = 0, j = next.size() - 1; i < next.size(); j = i++)
    sweepEdge(painter, previous[j], previous[i], next[i], next[j]);
  painter.drawPolygon(next, Qt::WindingFill);
}

QPolygonF flattenNib(const QPainterPath& path, double size, double tolerance) {
  QPolygonF polygon;
  const auto append = [&](auto&& self, QPointF a, QPointF b, QPointF c, QPointF d) -> void {
    // Subtract the straight chord written as a cubic. The two interior
    // Bernstein weights sum to at most 3/4, for every point of the nib.
    const double error = .75 * size * std::max(length(b - (2 * a + d) / 3), length(c - (a + 2 * d) / 3));
    if (error <= tolerance) {
      polygon << d;
      return;
    }
    const QPointF ab = (a + b) / 2, bc = (b + c) / 2, cd = (c + d) / 2;
    const QPointF abc = (ab + bc) / 2, bcd = (bc + cd) / 2, mid = (abc + bcd) / 2;
    self(self, a, ab, abc, mid);
    self(self, mid, bcd, cd, d);
  };
  for (int i = 0; i < path.elementCount(); ++i) {
    const auto e = path.elementAt(i);
    if (e.isMoveTo() && i != 0) return {};
    if (e.isCurveTo()) {
      const QPointF c = path.elementAt(++i), d = path.elementAt(++i);
      append(append, polygon.back(), e, c, d);
    } else polygon << QPointF(e);
  }
  if (polygon.size() < 4 || !polygon.isClosed()) return {};
  polygon.removeLast();
  return polygon;
}

// Each piece is smooth in its own time coordinate. Stretch its time interval by
// the length of the cubic so subdividing the source path does not force a stop.
struct SweepPiece {
  const CubicSegment& curve;
  const PenShapeParams& pen;
  size_t segment;
  double t0, t1, start, end, duration;
  double dw, dh, drx, dry;  // half-width, half-height and corner radii rates per local t
  double turn, anglePerLength;
  QPointF acc0, acc1;
  double jump = 0;  // bound on the change of rim velocity at the start, per sweep time

  double localTime(double s) const { return std::clamp(t0 + (s - start) / duration, t0, t1); }
  QPointF acceleration(double t) const { return (1 - t) * acc0 + t * acc1; }
  double reach(double t) const { return std::hypot(pen.width / 2 + t * dw, pen.height / 2 + t * dh); }
  double angularVelocity(double t) const {
    return anglePerLength == 0 ? turn : anglePerLength * length(velocity(curve, t));
  }
  double accelerationBound(double from, double to) const {
    const QPointF a = acceleration(from);
    const double bend = std::max(length(a), length(acceleration(to)));
    double omega = std::abs(turn), alpha = 0;
    if (anglePerLength != 0) {
      // The three control points of the restricted quadratic velocity bound its norm.
      const QPointF v = velocity(curve, from);
      omega = std::abs(anglePerLength) * std::max({length(v), length(v + (to - from) * a / 2), length(velocity(curve, to))});
      alpha = std::abs(anglePerLength) * bend;
    }
    const double resize = std::hypot(std::max(std::abs(dw), std::abs(dw - drx)), std::max(std::abs(dh), std::abs(dh - dry)));
    // Twice differentiate C(t) + R(angle(t)) U(t), where U is linear on this piece.
    return (bend + std::max(reach(from), reach(to)) * (omega * omega + alpha) + 2 * resize * omega) / (duration * duration);
  }
  double velocityJump(const SweepPiece& before) const {
    const QPointF centerJump = velocity(curve, t0) / duration - velocity(before.curve, before.t1) / before.duration;
    const double angleJump = angularVelocity(t0) / duration - before.angularVelocity(before.t1) / before.duration;
    const double w = dw / duration - before.dw / before.duration, h = dh / duration - before.dh / before.duration;
    const double rx = drx / duration - before.drx / before.duration, ry = dry / duration - before.dry / before.duration;
    return length(centerJump) + reach(t0) * std::abs(angleJump) +
           std::hypot(std::max(std::abs(w), std::abs(w - rx)), std::max(std::abs(h), std::abs(h - ry)));
  }
};

std::vector<double> sweepSteps(const QVector<Knot>& knots, const std::vector<CubicSegment>& trajectory,
                               const StrokeRotation* rotation, bool customNib, double tolerance) {
  std::vector<double> steps{0};
  if (trajectory.empty()) return steps;
  constexpr double radians = std::numbers::pi / 180;
  const QPointF origin = trajectory.front().p0, chord = trajectory.back().p1 - origin;
  bool straightTranslation = true;
  std::vector<SweepPiece> pieces;
  for (size_t i = 0; i < trajectory.size(); ++i) {
    const auto& c = trajectory[i];
    const auto& a = knots[int(i)].penParams;
    const auto& b = knots[int(i + 1)].penParams;
    const double dw = (b.width - a.width) / 2, dh = (b.height - a.height) / 2, dr = customNib ? 0 : b.radius - a.radius;
    const double turn = radians * (rotation ? rotation->atKnot(i + 1) - rotation->atKnot(i)
                                             : std::remainder(knots[int(i + 1)].penAngle - knots[int(i)].penAngle, 360.0));
    if (straightTranslation) {
      straightTranslation = turn == 0 && dw == 0 && dh == 0 && dr == 0;
      for (const auto point : {c.p0, c.c1, c.c2, c.p1})
        straightTranslation &= cross(chord, point - origin) == 0 && QPointF::dotProduct(point - origin, point - trajectory.back().p1) <= 0;
    }
    const double arc = rotation ? rotation->segmentLength(i) : arcLengthTo(c, 1);
    const double radius = std::max(std::hypot(a.width, a.height), std::hypot(b.width, b.height)) / 2;
    const double duration = arc > 0 ? arc : std::max(1., radius * std::abs(turn) + std::hypot(dw, dh) + std::abs(dr));
    std::vector<double> stops{0, 1};
    if (!customNib) {
      const auto splitAtClamp = [&](double x, double y) {
        if ((x < 0 && y > 0) || (x > 0 && y < 0)) stops.push_back(x / (x - y));
      };
      splitAtClamp(a.radius - a.width / 2, b.radius - b.width / 2);
      splitAtClamp(a.radius - a.height / 2, b.radius - b.height / 2);
      std::sort(stops.begin(), stops.end());
    }
    const double segmentStart = pieces.empty() ? 0 : pieces.back().end;
    for (size_t j = 1; j < stops.size(); ++j) {
      const double t0 = stops[j - 1], t1 = stops[j], mid = (t0 + t1) / 2;
      if (t0 == t1) continue;
      const double r = a.radius + mid * dr;
      const double drx = customNib ? 0 : r < a.width / 2 + mid * dw ? dr : dw;
      const double dry = customNib ? 0 : r < a.height / 2 + mid * dh ? dr : dh;
      SweepPiece piece{c, a, i, t0, t1, segmentStart + t0 * duration, segmentStart + t1 * duration, duration,
                       dw, dh, drx, dry, turn, rotation && arc > 0 ? turn / arc : 0,
                       6 * (c.p0 - 2 * c.c1 + c.c2), 6 * (c.c1 - 2 * c.c2 + c.p1)};
      if (!pieces.empty()) piece.jump = piece.velocityJump(pieces.back());
      pieces.push_back(piece);
    }
  }
  if (straightTranslation) return {0, double(trajectory.size())};

  const auto admissible = [&](size_t first, double a, size_t last, double b) {
    const double span = b - a;
    if (span == 0) return true;
    double maxAcceleration = 0, jumps = 0;
    for (size_t i = first; i <= last; ++i) {
      const auto& p = pieces[i];
      maxAcceleration = std::max(maxAcceleration, p.accelerationBound(p.localTime(a), p.localTime(b)));
      // A velocity discontinuity at s adds at most |jump| (s-a)(b-s)/(b-a)
      // to the linear interpolation error. This also covers sharp corners.
      if (i > first) jumps += p.jump * (p.start - a) * (b - p.start) / span;
    }
    return maxAcceleration * span * span / 8 + jumps <= tolerance * (1 + 1e-12);
  };

  // Each bound is monotone under interval inclusion. The furthest admissible
  // endpoint therefore leaves no more work than any earlier one. Iterating
  // gives the minimum number of spans admitted by the bound, across knots too.
  size_t first = 0;
  double start = 0;
  while (first < pieces.size()) {
    size_t last = first;
    double lo = start;
    while (last < pieces.size() && admissible(first, start, last, pieces[last].end)) lo = pieces[last++].end;
    if (last == pieces.size()) {
      steps.push_back(double(trajectory.size()));
      break;
    }
    double hi = pieces[last].end;
    for (int iteration = 0; iteration < 52; ++iteration) {
      const double mid = (lo + hi) / 2;
      if (mid == lo || mid == hi) break;
      if (admissible(first, start, last, mid)) lo = mid;
      else hi = mid;
    }
    if (lo <= start) return {};
    steps.push_back(pieces[last].segment + pieces[last].localTime(lo));
    first = last;
    start = lo;
  }
  return steps;
}

// Fit endpoint-tangent-constrained cubics by chord-length least squares. A shared
// tangent at a smooth split keeps both cubics aligned; corners use one-sided tangents.
void fitLoop(QPainterPath& path, QVector<QPointF>& points, double tolerance) {
  const int count = points.size();
  if (count < 3) return;
  points.append(QPointF(points.front()));
  QVector<double> distance(count + 1, 0);
  int opposite = 1;
  for (int i = 1; i <= count; ++i) {
    distance[i] = distance[i - 1] + length(points[i] - points[i - 1]);
    if (length(points[i] - points[0]) > length(points[opposite] - points[0])) opposite = i;
  }
  const auto tangent = [&](int i, bool outgoing) {
    const int window = std::min(3, (count - 1) / 2);
    const QPointF before = unit(points[i] - points[(i + count - window) % count]);
    const QPointF after = unit(points[(i + window) % count] - points[i]);
    if (QPointF::dotProduct(before, after) < 0.68) return outgoing ? after : before;
    return unit(before + after);
  };
  const auto fitSpan = [&](auto&& self, int lo, int hi) -> void {
    const QPointF p = points[lo], q = points[hi];
    if (hi == lo + 1) {
      path.cubicTo(p + (q - p) / 3, q - (q - p) / 3, q);
      return;
    }
    const QPointF left = tangent(lo, true), right = -tangent(hi, false);
    const double arc = distance[hi] - distance[lo];
    double aa = 0, ab = 0, bb = 0, ar = 0, br = 0;
    for (int i = lo + 1; i < hi; ++i) {
      const double t = (distance[i] - distance[lo]) / arc, s = 1 - t;
      const double b1 = 3 * s * s * t, b2 = 3 * s * t * t;
      const QPointF a = b1 * left, b = b2 * right;
      const QPointF residual = points[i] - (s * s * s + b1) * p - (t * t * t + b2) * q;
      aa += QPointF::dotProduct(a, a);
      ab += QPointF::dotProduct(a, b);
      bb += QPointF::dotProduct(b, b);
      ar += QPointF::dotProduct(a, residual);
      br += QPointF::dotProduct(b, residual);
    }
    const double det = aa * bb - ab * ab;
    double alpha = length(q - p) / 3, beta = alpha;
    if (det > 1e-10 * aa * bb) {
      const double x = (ar * bb - br * ab) / det, y = (br * aa - ar * ab) / det;
      if (x >= 0 && y >= 0) {
        alpha = std::min(x, arc);
        beta = std::min(y, arc);
      }
    }
    const CubicSegment curve{p, p + alpha * left, q + beta * right, q};
    double worst = 0;
    int split = lo + 1;
    for (int i = lo + 1; i < hi; ++i) {
      const QPointF error = curve.at((distance[i] - distance[lo]) / arc) - points[i];
      const double squared = QPointF::dotProduct(error, error);
      if (squared > worst) {
        worst = squared;
        split = i;
      }
    }
    if (worst <= tolerance * tolerance && count > 8) {
      path.cubicTo(curve.c1, curve.c2, q);
    } else {
      const int margin = std::max(1, (hi - lo) / 8);
      split = std::clamp(split, lo + margin, hi - margin);
      self(self, lo, split);
      self(self, split, hi);
    }
  };
  path.moveTo(points.front());
  fitSpan(fitSpan, 0, opposite);
  fitSpan(fitSpan, opposite, count);
  path.closeSubpath();
}

}  // namespace

StrokeRotation::StrokeRotation(const std::vector<CubicSegment>& trajectory, double startDegrees, double endDegrees)
    : m_distance{0}, m_start(startDegrees), m_turn(std::remainder(endDegrees - startDegrees, 360.0)) {
  if (m_turn == 180) m_turn = -180;  // Same half-turn convention as the MetaPost study.
  for (const auto& curve : trajectory)
    m_distance.push_back(m_distance.back() + arcLengthTo(curve, 1));
}

double StrokeRotation::atKnot(size_t index) const {
  const double fraction = m_distance.back() > 0 ? m_distance[index] / m_distance.back()
                                                : double(index) / std::max<size_t>(1, m_distance.size() - 1);
  return m_start + m_turn * fraction;
}

double StrokeRotation::at(size_t index, const CubicSegment& curve, double t) const {
  if (t <= 0) return atKnot(index);
  if (t >= 1) return atKnot(index + 1);
  if (m_distance.back() == 0) return std::lerp(atKnot(index), atKnot(index + 1), t);
  return m_start + m_turn * (m_distance[index] + arcLengthTo(curve, t)) / m_distance.back();
}

RasterStroke sweepNib(const QVector<Knot>& knots, const std::vector<CubicSegment>& trajectory,
                      const QPainterPath& nibProfile, const StrokeRotation* rotation, double tolerance) {
  RasterStroke result;
  if (knots.isEmpty() || trajectory.size() != size_t(knots.size() - 1) ||
      !(tolerance > 0) || !std::isfinite(tolerance)) return result;

  QPointF low = knots.front().pos, high = low;
  const auto extend = [&](QPointF p) {
    low = QPointF(std::min(low.x(), p.x()), std::min(low.y(), p.y()));
    high = QPointF(std::max(high.x(), p.x()), std::max(high.y(), p.y()));
  };
  double nibReach = 0, maxRadius = 0;
  for (const auto& k : knots) {
    extend(k.pos);
    nibReach = std::max(nibReach, std::hypot(k.penParams.width, k.penParams.height) / 2);
    maxRadius = std::max(maxRadius, std::min(k.penParams.radius, std::max(k.penParams.width, k.penParams.height) / 2));
  }
  for (const auto& c : trajectory) {
    extend(c.c1);
    extend(c.c2);
  }
  const QPointF extent = high - low + QPointF(2 * nibReach, 2 * nibReach);
  constexpr int maxSide = 1536, border = 2, supersampling = 2;
  const double scale = std::min(2.0, (maxSide - 2 * border) / std::max({1.0, extent.x(), extent.y()}));
  if (!(scale > 0) || !std::isfinite(extent.x()) || !std::isfinite(extent.y())) return result;
  const double pad = nibReach + border / scale;
  const QPointF origin = low - QPointF(pad, pad);
  result.pixelToScene = QTransform(1 / scale, 0, 0, 1 / scale, origin.x(), origin.y());
  const auto dimension = [&](double span) { return std::min(maxSide, int(std::ceil(span * scale)) + 2 * border); };
  const QSize size(dimension(extent.x()), dimension(extent.y()));
  QImage mask(size * supersampling, QImage::Format_Grayscale8);
  if (mask.isNull()) return result;
  mask.fill(0);
  QPainter painter(&mask);
  painter.scale(supersampling, supersampling);
  painter.setPen(Qt::NoPen);
  painter.setBrush(Qt::white);

  const double radians = std::numbers::pi / 180;
  // Reserve part of the geometric error budget for flattening the nib itself.
  const double nibTolerance = (maxRadius > 0 || !nibProfile.isEmpty()) ? tolerance / 5 : 0;
  QVector<QPointF> quarterCircle;
  QPolygonF profile;
  if (nibProfile.isEmpty()) {
    const int corners = maxRadius > 0 ? std::max(1, int(std::ceil(std::numbers::pi / 2 * std::sqrt(maxRadius / (8 * nibTolerance))))) : 1;
    for (int i = 0; i <= corners; ++i) {
      const double a = std::numbers::pi / 2 * i / corners;
      quarterCircle.append({std::cos(a), std::sin(a)});
    }
  } else {
    profile = flattenNib(nibProfile, 2 * nibReach, nibTolerance);
    if (profile.isEmpty()) return {};
  }
  result.steps = sweepSteps(knots, trajectory, rotation, !profile.isEmpty(), tolerance - nibTolerance);
  if (result.steps.empty()) return {};
  const auto& first = knots.front();
  const double firstAngle = rotation ? rotation->atKnot(0) : first.penAngle;
  auto previous = nibAt((first.pos - origin) * scale, first.penParams, scale, firstAngle * radians, quarterCircle, profile);
  painter.drawPolygon(previous, Qt::WindingFill);
  for (size_t j = 1; j < result.steps.size(); ++j) {
    const double pathTime = result.steps[j];
    const size_t i = std::min(size_t(pathTime), trajectory.size() - 1);
    const auto& from = knots[int(i)];
    const auto& to = knots[int(i + 1)];
    const auto& curve = trajectory[i];
    const double t = pathTime - i;
    const PenShapeParams shape{std::lerp(from.penParams.width, to.penParams.width, t),
                               std::lerp(from.penParams.height, to.penParams.height, t),
                               std::lerp(from.penParams.radius, to.penParams.radius, t)};
    const double angle = rotation ? rotation->at(i, curve, t) : from.penAngle + t * std::remainder(to.penAngle - from.penAngle, 360.);
    auto next = nibAt((curve.at(t) - origin) * scale, shape, scale, angle * radians, quarterCircle, profile);
    sweepBetween(painter, previous, next);
    previous = std::move(next);
  }
  painter.end();
  result.coverage = mask.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
  return result;
}

QPainterPath fitInkContours(const QImage& coverage, double tolerancePixels) {
  QPainterPath result;
  result.setFillRule(Qt::OddEvenFill);
  if (coverage.isNull() || coverage.format() != QImage::Format_Grayscale8) return result;

  // March the 50% coverage isoline through pixel centres, with a virtual clear
  // border. A grid edge has one shared crossing, identified by its position and axis.
  const int width = coverage.width(), height = coverage.height(), stride = width + 2;
  std::map<int, int> next;
  for (int y = 0; y <= height; ++y) {
    const uchar* upper = y ? coverage.constScanLine(y - 1) : nullptr;
    const uchar* lower = y < height ? coverage.constScanLine(y) : nullptr;
    int a = 0, d = 0;
    for (int x = 0; x <= width; ++x) {
      const int b = upper && x < width ? upper[x] : 0, c = lower && x < width ? lower[x] : 0;
      const int pattern = (a >= 128) | ((b >= 128) << 1) | ((c >= 128) << 2) | ((d >= 128) << 3);
      const int top = 2 * (y * stride + x), left = top + 1, right = top + 3, bottom = top + 2 * stride;
      switch (pattern) {
        case 1:
          next[top] = left;
          break;
        case 2:
          next[right] = top;
          break;
        case 3:
          next[right] = left;
          break;
        case 4:
          next[bottom] = right;
          break;
        case 5:
          if ((a - 127.5) * (c - 127.5) > (b - 127.5) * (d - 127.5)) {
            next[top] = right;
            next[bottom] = left;
          } else {
            next[top] = left;
            next[bottom] = right;
          }
          break;
        case 6:
          next[bottom] = top;
          break;
        case 7:
          next[bottom] = left;
          break;
        case 8:
          next[left] = bottom;
          break;
        case 9:
          next[top] = bottom;
          break;
        case 10:
          if ((b - 127.5) * (d - 127.5) > (a - 127.5) * (c - 127.5)) {
            next[right] = bottom;
            next[left] = top;
          } else {
            next[right] = top;
            next[left] = bottom;
          }
          break;
        case 11:
          next[right] = bottom;
          break;
        case 12:
          next[left] = right;
          break;
        case 13:
          next[top] = right;
          break;
        case 14:
          next[left] = top;
          break;
      }
      a = b;
      d = c;
    }
  }
  const auto sample = [&](int x, int y) -> double {
    return x >= 0 && x < width && y >= 0 && y < height ? coverage.constScanLine(y)[x] : 0;
  };
  while (!next.empty()) {
    const int first = next.begin()->first;
    int edge = first;
    QVector<QPointF> ring;
    do {
      const int x = (edge / 2) % stride - 1, y = (edge / 2) / stride - 1;
      const int dy = edge % 2, dx = 1 - dy;
      const double a = sample(x, y), b = sample(x + dx, y + dy);
      const double t = (127.5 - a) / (b - a);
      ring.append({x + 0.5 + t * dx, y + 0.5 + t * dy});
      const auto link = next.find(edge);
      Q_ASSERT(link != next.end());
      edge = link->second;
      next.erase(link);
    } while (edge != first);
    fitLoop(result, ring, tolerancePixels);
  }
  return result;
}

}  // namespace nibenvelope
