#include "LayoutWindow.h"

#include <QFileInfo>
#include <QThread>

#include <algorithm>
#include <memory>

#include "Layout/GlyphVis.h"
#include "Layout/SaveCollision.h"
#include "font.hpp"

#include "Pdf/MushafPdfExport.h"

namespace {
using namespace digitalkhatt::layout;

void highlightCollisions(LayoutPage& page, const CollisionPage& collisions) {
  for (const auto& contact : collisions.contacts) {
    const auto [firstLine, firstGlyph] = collisions.glyphs[contact.first];
    const auto [secondLine, secondGlyph] = collisions.glyphs[contact.second];
    page[firstLine].glyphs[firstGlyph].color = 0xFF000000;
    page[secondLine].glyphs[secondGlyph].color = 0xFF000000;
  }
}

struct PageFindings {
  bool hasCollisions = false;
  QVector<OverlapResult> overlaps;
};

std::vector<PageFindings> scanCollisionPages(OtLayout& layout, LayoutPageList& pages,
                                            const OptParams& params, double emScale) {
  SaveCollision scanner(layout);
  std::vector<PreparedCollisionPage> prepared;
  prepared.reserve(pages.size());
  for (const auto& page : pages) {
    prepared.push_back(scanner.prepare(page, params, CollisionHeadings::Include));
  }

  const int count = static_cast<int>(pages.size());
  const int pagesPerThread = std::max(1, (count + 11) / 12);
  const double minimumGap = params.collisionReportMinGap * emScale;
  std::vector<PageFindings> findings(pages.size());
  std::vector<std::unique_ptr<QThread>> workers;
  for (int begin = 0; begin < count; begin += pagesPerThread) {
    const int end = std::min(count, begin + pagesPerThread);
    workers.emplace_back(QThread::create([&, begin, end] {
      for (int index = begin; index < end; ++index) {
        auto& page = pages[index];
        const auto collisions = prepared[index].scan(page, minimumGap);
        auto& result = findings[index];
        result.hasCollisions = !collisions.contacts.empty();
        highlightCollisions(page, collisions);
        for (const auto& contact : collisions.contacts) {
          const auto [line, first] = collisions.glyphs[contact.first];
          const auto [secondLine, second] = collisions.glyphs[contact.second];
          if (line != secondLine) continue;
          OverlapResult overlap;
          overlap.pageIndex = index;
          overlap.lineIndex = line;
          overlap.prevGlyph = first;
          overlap.nextGlyph = second;
          result.overlaps.append(overlap);
        }
      }
    }));
  }
  for (auto& worker : workers) worker->start();
  for (auto& worker : workers) worker->wait();
  return findings;
}

}  // namespace

void LayoutWindow::adjustOverlapping2(LayoutPageList& pages, int lineWidth,
                                      const OriginalPageList& originalPages, double emScale) {
  const auto findings = scanCollisionPages(*m_otlayout, pages, m_solverParams, emScale);
  QVector<OverlapResult> overlaps;
  for (const auto& page : findings) overlaps += page.overlaps;
  generateOverlapLookups(pages, originalPages, overlaps);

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

  for (int pIndex = 0; pIndex < static_cast<int>(findings.size()); ++pIndex) {
    if (!findings[pIndex].hasCollisions) continue;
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

      auto glyphCode = m_otlayout->unicodeToGlyphCode[1632 + digit];

      auto& digitglyph = m_otlayout->glyphs[m_otlayout->glyphNamePerCode[glyphCode]];
      GlyphLayoutInfo glyphInfo;

      glyphInfo.codepoint = glyphCode;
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
}

void LayoutWindow::highlightPageCollisions(LayoutPage& page, double emScale) {
  digitalkhatt::layout::SaveCollision scanner(*m_otlayout);
  const auto prepared = scanner.prepare(page, m_solverParams, digitalkhatt::layout::CollisionHeadings::Include);
  highlightCollisions(page, prepared.scan(page, m_solverParams.collisionReportMinGap * emScale));
}
