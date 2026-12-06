#pragma once

#include "digitalkhatt/pdf/MushafPdfWriter.h"

class QWidget;

struct MushafPdfPageNumber {
  int page;
  int surahsBefore;
};

bool exportMushafPdf(OtLayout& layout, digitalkhatt::pdf::MushafPdfWriter::Options options,
                     const LayoutPageList& pages, const OriginalPageList& text,
                     QWidget* parent, const std::vector<MushafPdfPageNumber>& pageNumbers = {});
