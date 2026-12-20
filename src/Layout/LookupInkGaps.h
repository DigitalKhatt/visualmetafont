#pragma once

#include <QPainterPath>
#include <QString>
#include <QStringList>
#include <optional>
#include <vector>

struct ProofInk {
  QString glyph;
  QPainterPath path;  // In the same font-unit coordinates for every glyph.
};
struct InkNeighbour {
  QString glyph;
  double x, gap;
};
struct HorizontalInkGaps {
  double left, right, y;
  std::optional<InkNeighbour> leftInk, rightInk;
  QStringList overlapping;
};

// Follow a horizontal slice through filled outlines. An open side stays open.
std::optional<HorizontalInkGaps> horizontalInkGaps(const std::vector<ProofInk>& word, size_t mark,
                                                   double fraction);
