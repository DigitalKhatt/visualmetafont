#include <QFile>
#include <QTreeView>
#include <QtSql>
#include <QtWidgets>

#include "JustificationContext.h"
#include "LayoutWindow.h"
#include "hb-ot-layout-gsub-table.hh"

// #include "hb-font.hh"
// #include "hb-buffer.hh"
// #include "hb-ft.hh"

#include "GraphicsSceneAdjustment.h"
#include "GraphicsViewAdjustment.h"
#include "font.hpp"
#include "glyph.hpp"
#include "qurantext/quran.h"
// #include <QGLWidget>

#include <algorithm>
#include <vector>

#include "GlyphItem.h"
#include "GlyphVis.h"
#include "GlyphRenderingQt.h"
#include "Lookup.h"
#include "automedina/automedina.h"
#include "qpoint.h"

#include "Pdf/MushafPdfExport.h"

#include <Subtable.h>
#include <math.h>

#include <chrono>
#include <iostream>
#include <set>
#include <unordered_set>

#include "Export/ExportToHTML.h"
#include "Export/GenerateLayout.h"
#include "gllobal_strings.h"
#include "to_opentype.h"

void LayoutWindow::adjustOverlapping(LayoutPageList& pages,
                                     int lineWidth,
                                     OriginalPageList originalPages,
                                     double emScale, bool sameLine,
                                     bool interLine) {
  int totalpageNb = pages.size();

  int nbthreads = 12;
  int pageperthread = totalpageNb / nbthreads;
  int remainingPages = totalpageNb;

  std::vector<QThread*> threads;
  std::vector<QVector<int>*> overlappages;

  std::vector<QVector<OverlapResult>*> overlapResults;

  // fetch all gryph initially otherwise mpost is not thread safe when executing
  // getAlternate
  for (auto& page : pages) {
    for (auto& line : page) {
      for (auto& glyph : line.glyphs) {
        // GlyphVis* currentGlyph =
        m_otlayout->getGlyph(glyph);
      }
    }
  }

  while (remainingPages != 0) {
    int begin = totalpageNb - remainingPages;
    if (pageperthread == 0 || remainingPages < pageperthread) {
      pageperthread = remainingPages;
    }

    remainingPages -= pageperthread;

    QVector<int>* set = new QVector<int>();

    overlappages.push_back(set);

    QVector<OverlapResult>* result1 = new QVector<OverlapResult>();

    overlapResults.push_back(result1);

    QThread* thread =
        QThread::create([this, &pages, result1, begin, pageperthread, set,
                         lineWidth, emScale, sameLine, interLine] {
          adjustOverlapping(pages, lineWidth, begin, pageperthread, *set,
                            emScale, *result1, sameLine, interLine);
        });

    threads.push_back(thread);

    thread->start();
  }

  for (auto t : threads) {
    t->wait();
    delete t;
  }

  QVector<OverlapResult> overlapResult;

  QMap<QVector<int>, OverlapResult> sequences;

  for (auto overlaps : overlapResults) {
    for (auto& overlap : *overlaps) {
      auto& page = pages[overlap.pageIndex];
      auto& line = page[overlap.lineIndex];
      QVector<int> sequence;
      for (int i = overlap.prevGlyph; i <= overlap.nextGlyph; i++) {
        auto& glyphLayout = line.glyphs[i];
        sequence.append(glyphLayout.codepoint);
      }

      overlapResult.append(overlap);
      /*if (!sequences.contains(sequence)) {
        sequences.insert(sequence, overlap);
        overlapResult.append(overlap);
      }*/
    }
    delete overlaps;
  }

  generateOverlapLookups(pages, originalPages, overlapResult);

  std::vector<int> surahsBeforePage;
  surahsBeforePage.reserve(pages.size());
  int surahsBefore = 0;
  for (const auto& page : pages) {
    surahsBeforePage.push_back(surahsBefore);
    surahsBefore += std::count_if(page.begin(), page.end(),
                                  [](const auto& line) { return line.type == LineType::Sura; });
  }
  std::vector<MushafPdfPageNumber> pageNumbers;
  LayoutPageList newpages;
  OriginalPageList neworiginalPages;

  for (auto t : overlappages) {
    for (auto pIndex : *t) {
      newpages.push_back(pages[pIndex]);
      neworiginalPages.push_back(originalPages[pIndex]);

      // ADD page number

      int pageNumber = pIndex + 1;
      pageNumbers.push_back({pageNumber, surahsBeforePage[pIndex]});
      int digits[] = {-1, -1, -1};

      if (pageNumber < 10) {
        digits[0] = pageNumber;
      } else if (pageNumber < 100) {
        digits[0] = pageNumber % 10;
        digits[1] = pageNumber / 10;
      } else {
        digits[0] = pageNumber % 10;
        digits[1] = (pageNumber / 10) % 10;
        digits[2] = pageNumber / 100;
      }

      int totalwidth = 0;
      LineLayoutInfo lineInfo;

      for (int i = 0; i < 3; i++) {
        int digit = digits[i];
        if (digit == -1) break;

        auto& digitglyph =
            m_otlayout->glyphs[m_otlayout->glyphNamePerCode[1632 + digit]];
        GlyphLayoutInfo glyphInfo;

        glyphInfo.codepoint = 1632 + digit;
        glyphInfo.cluster = 0;
        glyphInfo.x_advance = (int)digitglyph.width + 40 << OtLayout::SCALEBY;
        glyphInfo.x_offset = 0;
        glyphInfo.y_offset = 0;
        glyphInfo.lookup_index = 0;
        glyphInfo.subtable_index = 0;
        glyphInfo.base_codepoint = 0;
        glyphInfo.parameters = {};

        lineInfo.glyphs.push_back(glyphInfo);

        totalwidth += glyphInfo.x_advance;
      }
      lineInfo.fontSize = emScale;
      lineInfo.ystartposition = 27400 + 200 << OtLayout::SCALEBY;
      lineInfo.xstartposition = static_cast<int>((lineWidth - totalwidth * emScale) / 2);

      auto& curpage = newpages.back();

      curpage.push_back(lineInfo);

      auto& gg = neworiginalPages.back();
      gg.push_back(QString::number(pageNumber).toStdU16String());
    }
  }
  if (newpages.empty()) {
    newpages.emplace_back();
    neworiginalPages.emplace_back();
  }
  const QFileInfo fileInfo(m_font->filePath());
  digitalkhatt::pdf::MushafPdfWriter::Options options;
  options.output = (fileInfo.path() + "/output/overlapping.pdf").toStdString();
  options.pageHeightMM = 147.5;
  options.textWidth = lineWidth;
  options.notice = false;
  exportMushafPdf(*m_otlayout, std::move(options), newpages, neworiginalPages, this, pageNumbers);
  for (auto* indices : overlappages) delete indices;
}
// taken from Qt qt/src/gui/graphicsview/qgraphicsitem.cpp
static QPainterPath qt_graphicsItem_shapeFromPath(const QPainterPath& path,
                                                  const QPen& pen) {
  // We unfortunately need this hack as QPainterPathStroker will set a width
  // of 1.0 if we pass a value of 0.0 to QPainterPathStroker::setWidth()
  const qreal penWidthZero = qreal(0.00000001);
  if (path == QPainterPath() || pen == Qt::NoPen) return path;
  QPainterPathStroker ps;
  ps.setCapStyle(pen.capStyle());
  if (pen.widthF() <= 0.0)
    ps.setWidth(penWidthZero);
  else
    ps.setWidth(pen.widthF());
  ps.setJoinStyle(pen.joinStyle());
  ps.setMiterLimit(pen.miterLimit());
  QPainterPath p = ps.createStroke(path);
  p.addPath(path);
  return p;
}

void LayoutWindow::adjustOverlapping(LayoutPageList& pages,
                                     int lineWidth, int beginPage, int nbPages,
                                     QVector<int>& set, double emScale,
                                     QVector<OverlapResult>& result,
                                     bool sameLine, bool interLine) {
  double minDistance = 10;

  QPen pen = QPen();
  pen.setWidth(std::ceil(minDistance * emScale));

  for (int p = beginPage; p < beginPage + nbPages; p++) {
    auto& page = pages[p];

    QList<QList<QPoint>> pagePositions;
    bool intersection = false;

    for (int l = 0; l < page.size(); l++) {
      auto& line = page[l];

      double currentxPos = -line.xstartposition;
      int currentyPos =
          line.ystartposition - (m_otlayout->topSpace() << OtLayout::SCALEBY);

      QList<QPoint> linePositions;

      for (int g = 0; g < line.glyphs.size(); g++) {
        auto& glyphLayout = line.glyphs[g];

        const auto& glyphName = m_otlayout->glyphNamePerCode[glyphLayout.codepoint];
        currentxPos -= glyphLayout.x_advance * line.horizontalScale();
        QPoint pos(currentxPos + (glyphLayout.x_offset * line.horizontalScale()),
                   currentyPos - (glyphLayout.y_offset * line.fontSize));

        linePositions.append(QPoint{pos.x(), pos.y()});
      }

      pagePositions.append(linePositions);
    }

    for (int l = 0; l < page.size(); l++) {
      auto& line = page[l];

      QTransform pathtransform;
      pathtransform = pathtransform.scale(line.fontSize * line.xscale * 1.00,
                                          -line.fontSize * 1.00);

      QList<QPoint>& linePositions = pagePositions[l];
      LineLayoutInfo suraName;

      QVector<QPainterPath> paths;

      for (int g = 0; g < line.glyphs.size(); g++) {
        auto& glyphLayout = line.glyphs[g];

        const auto& glyphName = m_otlayout->glyphNamePerCode[glyphLayout.codepoint];

        GlyphVis& currentGlyph = *m_otlayout->getGlyph(glyphLayout);
        QPoint pos = linePositions[g];
        QPainterPath path;
        if (!glyphName.find("space") != std::string::npos && !glyphName.find("cgj") != std::string::npos) {
          auto gg = qt_graphicsItem_shapeFromPath(
              digitalkhatt::qt::pathForGlyph(currentGlyph), pen);
          path = pathtransform.map(gg);
          path.translate(pos);

          paths.append(path);
        } else {
          paths.append(path);
        }

        if (glyphName.find("space") != std::string::npos || glyphName.find("linefeed") != std::string::npos ||
            !m_otlayout->glyphs.contains(glyphName))
          continue;

        // bool isIsol = glyphName.find("isol") != std::string::npos;

        // bool isFina = glyphName.find(".fina") != std::string::npos;

        bool isMark =
            digitalkhatt::layout::classesOrEmpty(m_otlayout->glyphClasses(), "marks").contains(glyphName);

        // bool isWaqfMark =
        // m_otlayout->automedina->classes["waqfmarks"].contains(glyphName);

        // verify with the line above
        // if (l > 0 && false) {
        if (interLine && l > 0) {
          int prev_index = l - 1;
          QList<QPoint>& prev_linePositions = pagePositions[prev_index];
          auto& prev_line = page[prev_index];

          for (int prev_g = 0; prev_g < prev_line.glyphs.size(); prev_g++) {
            auto& prev_glyphLayout = prev_line.glyphs[prev_g];
            const auto& prev_glyphName = m_otlayout->glyphNamePerCode[prev_glyphLayout.codepoint];

            bool isPrevMark = digitalkhatt::layout::classesOrEmpty(m_otlayout->glyphClasses(), "marks").contains(
                prev_glyphName);
            bool isPrevrSpace = prev_glyphName.find("space") != std::string::npos ||
                                prev_glyphName.find("linefeed") != std::string::npos;
            // bool isPrevIsol = prev_glyphName.find("isol") != std::string::npos;

            if ((isMark || isPrevMark) &&
                !isPrevrSpace) {  //|| isIsol || isPrevIsol

              GlyphVis& otherGlyph = *m_otlayout->getGlyph(prev_glyphLayout);

              QPoint otherpos = prev_linePositions[prev_g];

              // auto gg = qt_graphicsItem_shapeFromPath(otherGlyph.path, pen);
              // QPainterPath otherpath = pathtransform.map(gg);

              QPainterPath otherpath = pathtransform.map(
                  digitalkhatt::qt::pathForGlyph(otherGlyph));
              otherpath.translate(otherpos);
              if (path.intersects(otherpath)) {
                glyphLayout.color = 0xFF000000;
                prev_glyphLayout.color = 0xFF000000;
                intersection = true;
              }
            }
          }
        }

        if (sameLine) {
          bool isSameWord = true;

          for (int gg = g - 1; gg >= 0; gg--) {
            auto& otherglyphLayout = line.glyphs[gg];
            const auto& otherglyphName = m_otlayout->glyphNamePerCode[otherglyphLayout.codepoint];

            bool isOtherSpace = otherglyphName.find("space") != std::string::npos ||
                                otherglyphName.find("linefeed") != std::string::npos;

            if (isOtherSpace) {
              isSameWord = false;
              continue;
            }

            if (isSameWord) {
              // TODO include lam.init kaf.medi for example

              bool isPrevInit = otherglyphName.find(".init") != std::string::npos;
              bool isPrevMedi = otherglyphName.find(".medi") != std::string::npos;

              if (glyphName.find(".fina") != std::string::npos && (isPrevMedi || isPrevInit))
                continue;
              if (glyphName.find(".medi") != std::string::npos && (isPrevMedi || isPrevInit))
                continue;
            }

            GlyphVis& otherGlyph = *m_otlayout->getGlyph(otherglyphLayout);
            QPointF otherpos = linePositions[gg];

            QPainterPath& otherpath = paths[gg];

            if (path.intersects(otherpath)) {
              glyphLayout.color = 0xFF000000;

              otherglyphLayout.color = 0xFF000000;
              intersection = true;

              OverlapResult overlap;

              overlap.pageIndex = p;
              overlap.lineIndex = l;
              overlap.nextGlyph = g;
              overlap.prevGlyph = gg;

              result.append(overlap);
            }
          }
        }
      }
    }

    if (intersection) {
      set.append(p);
    }
  }
}
