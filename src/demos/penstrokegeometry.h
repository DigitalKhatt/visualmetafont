#pragma once

#include <QImage>
#include <QPainterPath>
#include <QTransform>
#include <QVector>
#include <optional>
#include <vector>

namespace nibenvelope {

struct CubicSegment {
  QPointF p0, c1, c2, p1;
  QPointF at(double t) const {
    const double s = 1 - t;
    return s * s * s * p0 + 3 * s * s * t * c1 + 3 * s * t * t * c2 + t * t * t * p1;
  }
};

enum class KnotContinuity { Smooth,
                            Corner };
struct PenShapeParams {
  double width = 98;
  double height = 20;
  double radius = 10;
};
struct Knot {
  QPointF pos;
  PenShapeParams penParams;
  std::optional<double> inDirDeg, outDirDeg;
  std::optional<QPointF> inControl, outControl;  // offsets from pos for a saved cubic
  double leftTension = 1.0, rightTension = 1.0;
  double penAngle = 78;  // degrees in scene coordinates
  KnotContinuity continuity = KnotContinuity::Smooth;
};

struct RasterStroke {
  QImage coverage;  // 8-bit grayscale, zero is outside the ink
  QTransform pixelToScene;
  std::vector<double> steps;  // Path times of the deposited poses, including entry and lift
};

class StrokeRotation {
 public:
  StrokeRotation(const std::vector<CubicSegment>& trajectory, double startDegrees, double endDegrees);
  double atKnot(size_t index) const;
  double at(size_t index, const CubicSegment& curve, double t) const;
  double segmentLength(size_t index) const { return m_distance[index + 1] - m_distance[index]; }

 private:
  std::vector<double> m_distance;
  double m_start, m_turn;
};

inline constexpr double defaultSweepTolerance = 0.10;  // font units, before rasterization
// A supplied nib is a closed profile centered in a unit-width, unit-height box.
RasterStroke sweepNib(const QVector<Knot>& knots, const std::vector<CubicSegment>& trajectory,
                      const QPainterPath& nibProfile = {}, const StrokeRotation* rotation = nullptr,
                      double tolerance = defaultSweepTolerance);
QPainterPath fitInkContours(const QImage& coverage, double tolerancePixels);

}  // namespace nibenvelope
