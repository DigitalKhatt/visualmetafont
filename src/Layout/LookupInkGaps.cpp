#include "LookupInkGaps.h"
#include <algorithm>
#include <cmath>

namespace {
using Span = std::pair<double, double>;
std::vector<Span> filledSpans(const QPainterPath& ink, double y) {
  if (ink.isEmpty() || y < ink.boundingRect().top() || y > ink.boundingRect().bottom()) return {};
  std::vector<double> crossings;
  for (const auto& contour : ink.toSubpathPolygons()) {
    for (int i = 0; i < contour.size(); ++i) {
      const auto& a = contour.at(i);
      const auto& b = contour.at((i + 1) % contour.size());
      if ((a.y() > y) == (b.y() > y)) continue;
      crossings.push_back(a.x() + (y - a.y()) * (b.x() - a.x()) / (b.y() - a.y()));
    }
  }
  std::sort(crossings.begin(), crossings.end());
  std::vector<Span> filled;
  for (size_t i = 1; i < crossings.size(); ++i) {
    const double left = crossings[i - 1], right = crossings[i];
    if (right > left && ink.contains({(left + right) / 2, y})) filled.emplace_back(left, right);
  }
  return filled;
}
}  // namespace
std::optional<HorizontalInkGaps> horizontalInkGaps(const std::vector<ProofInk>& word, size_t mark,
                                                   double fraction) {
  if (mark >= word.size()) return {};
  const auto bounds = word[mark].path.boundingRect();
  const double y = bounds.top() + fraction * bounds.height();
  const auto selected = filledSpans(word[mark].path, y);
  if (selected.empty()) return {};
  HorizontalInkGaps gaps{selected.front().first, selected.back().second, y, {}, {}};
  for (size_t i = 0; i < word.size(); ++i) {
    if (i == mark) continue;
    for (const auto& [low, high] : filledSpans(word[i].path, y)) {
      if (std::any_of(selected.begin(), selected.end(),
                      [&](const auto& span) { return low < span.second && high > span.first; }) &&
          !gaps.overlapping.contains(word[i].glyph))
        gaps.overlapping << word[i].glyph;
      if (low <= gaps.left) {
        const double edge = std::min(high, gaps.left);
        if (!gaps.leftInk || edge > gaps.leftInk->x)
          gaps.leftInk = InkNeighbour{word[i].glyph, edge, gaps.left - edge};
      }
      if (high >= gaps.right) {
        const double edge = std::max(low, gaps.right);
        if (!gaps.rightInk || edge < gaps.rightInk->x)
          gaps.rightInk = InkNeighbour{word[i].glyph, edge, edge - gaps.right};
      }
    }
  }
  return gaps;
}
