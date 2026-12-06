#include "MushafPdfExport.h"

#include <QDebug>
#include <QFile>
#include <QMessageBox>

#include <algorithm>
#include <stdexcept>

namespace {
std::string readResource(const char* path) {
  QFile file(QString::fromLatin1(path));
  if (!file.open(QIODevice::ReadOnly)) {
    throw std::runtime_error(std::string("Cannot open ") + path);
  }
  return file.readAll().toStdString();
}
}

bool exportMushafPdf(OtLayout& layout, digitalkhatt::pdf::MushafPdfWriter::Options options,
                     const LayoutPageList& pages, const OriginalPageList& text,
                     QWidget* parent, const std::vector<MushafPdfPageNumber>& pageNumbers) {
  try {
    if (pages.size() != text.size() || (!pageNumbers.empty() && pageNumbers.size() != pages.size())) {
      throw std::runtime_error("The PDF layout and source text have different page counts");
    }
    if (!options.output.parent_path().empty()) {
      std::filesystem::create_directories(options.output.parent_path());
    }
    options.title = "Old Madinah Mushaf";
    options.creator = "Visual MetaFont Editor";
    options.subject = "Experimental Digital Mushaf";
    options.keywords = "Quran,Mushaf,DigitalKhatt,Arabic Typography,Dynamic Justification";
    options.bundledResources = digitalkhatt::pdf::MushafPdfWriter::Resources{
        readResource(":/images/surahframe.pdf"),
        readResource(":/fonts/icomoon.ttf"),
        readResource(":/fonts/surahCodes.json")};

    digitalkhatt::pdf::MushafPdfWriter writer(layout, options);
    writer.validatePages(pages);
    writer.start();
    int surahsBefore = 0;
    for (size_t i = 0; i < pages.size(); ++i) {
      const auto& page = pages[i];
      const auto number = pageNumbers.empty() ? MushafPdfPageNumber{static_cast<int>(i + 1), surahsBefore}
                                               : pageNumbers.at(i);
      writer.appendPage(page, text.at(i), number.page, number.surahsBefore);
      surahsBefore += std::count_if(page.begin(), page.end(),
                                    [](const auto& line) { return line.type == LineType::Sura; });
    }
    writer.finish();
    return true;
  } catch (const std::exception& error) {
    qWarning() << "Mushaf PDF export failed:" << error.what();
    QMessageBox::critical(parent, QObject::tr("Mushaf export failed"), QString::fromUtf8(error.what()));
    return false;
  }
}
