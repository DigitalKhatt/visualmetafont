#pragma once

#include <QPainterPath>
#include <QPicture>

#include "GlyphVis.h"
#include "glyph.hpp"

namespace digitalkhatt::qt {

inline QPainterPath pathForGlyph(const GlyphVis& glyph) {
  return Glyph::pathFromBody(glyph.mpPath());
}

inline QPicture pictureForGlyph(const GlyphVis& glyph) {
  return Glyph::pictureFromBody(glyph.mpPath());
}

}  // namespace digitalkhatt::qt
