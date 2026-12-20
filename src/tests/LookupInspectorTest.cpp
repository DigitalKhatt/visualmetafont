#include "glyph.hpp"
#include "LayoutWindow.h"
#include "font.hpp"
#include "LookupPatternEditor.h"
#include "LookupProofBrowser.h"
#include "LookupManuscript.h"
#include "LookupInkGaps.h"
#include "LookupTextProof.h"
#include "MPFont.h"
#include "MushafLayout.h"
#include "OtLayout.h"
#include "digitalkhatt/project/GlyphSources.h"
#include <QtTest>
#include <QtWidgets>
#include <QSqlQuery>
#include <QSqlError>
#include <hb.h>
#include <filesystem>
#include <iostream>

using namespace digitalkhatt::layout;
namespace {
void require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}
QByteArray read(const QString& path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error(f.errorString().toStdString());
  return f.readAll();
}
template <class T>
T* control(QWidget& w, QString name) {
  auto* found = w.findChild<T*>(name);
  if (!found) throw std::runtime_error("Missing control " + name.toStdString());
  return found;
}
void settle(const std::function<bool()>& condition, const char* message, int timeout = 10000) {
  QElapsedTimer timer;
  timer.start();
  while (!condition() && timer.elapsed() < timeout) QTest::qWait(10);
  require(condition(), message);
}
void testHorizontalGaps() {
  ProofInk mark{"mark", {}}, left{"left", {}}, right{"right", {}};
  mark.path.addRect(8, 0, 4, 10);
  left.path.addRect(-5, 0, 10, 10);
  right.path.addRect(21, 0, 4, 10);
  auto gaps = horizontalInkGaps({mark, left, right}, 0, .5);
  require(gaps && gaps->leftInk->gap == 3 && gaps->rightInk->gap == 9,
          "Measure physical space on both sides");
  auto open = horizontalInkGaps({mark, left}, 0, .5);
  require(open && !open->rightInk, "An open side has no invented distance");
  left.path.addRect(9, 0, 1, 10);
  require(horizontalInkGaps({mark, left}, 0, .5)->overlapping.contains("left"),
          "Reveal ink inside the sign's slice");
}
void testReference(const QString& path) {
  QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "fixture");
  db.setDatabaseName(path);
  require(db.open(), "Create manuscript fixture");
  {
    QSqlQuery q(db);
    for (const auto& sql : {"CREATE TABLE words(page_id TEXT,line INTEGER,ordinal INTEGER,text TEXT,x "
                            "REAL,y REAL,w REAL,h REAL,id TEXT)",
                            "CREATE TABLE catalog_coordinates(page_id TEXT, pdf_to_raster TEXT)",
                            "CREATE TABLE catalog_page_art(page_id TEXT, vectors BLOB)",
                            "INSERT INTO words VALUES('page017',3,4,'أ',5,10,24,30,'fixture')",
                            "INSERT INTO catalog_coordinates VALUES('page017','[2,0,0,3,12,20]')"})
      require(q.exec(sql), "Create artwork records");
    q.prepare("INSERT INTO catalog_page_art VALUES('page017',?)");
    q.addBindValue(
        qCompress(R"({"paths":{"l3-w4-p1":{"d":"M5 10L5 30L29 40Z"},"l3-w40-p0":{"d":"M999 999Z"}}})")
            .mid(4));
    require(q.exec(), "Insert compressed contours");
  }
  db.close();
  db = {};
  QSqlDatabase::removeDatabase("fixture");
  LookupManuscript book;
  QString error;
  require(book.open(path, error), "Open read-only reference");
  auto art = book.word(17, 3, 4, QStringLiteral("ا\u034f\u0654"));
  require(art.sizeFU == QSizeF(792, 660) && art.svg.contains("M5 10") && !art.svg.contains("M999"),
          "Use each raster axis once, preserve the word crop, and match canonical Arabic");
  require(book.word(17, 3, 4, "ب").svg.isEmpty(),
          "Reject artwork belonging to another word at the same address");
  require(!book.open(path + ".missing", error) && !book.word(17, 3, 4, "أ").svg.isEmpty(),
          "A failed reference selection keeps the open reference");
}
void compareNative(OtLayout& layout, const QString& text, const PatternPreview& preview) {
  auto* font = layout.createFont(1, true, !layout.useNormAxisValues);
  auto* b = hb_buffer_create();
  hb_buffer_set_direction(b, HB_DIRECTION_RTL);
  hb_buffer_set_script(b, HB_SCRIPT_ARABIC);
  hb_buffer_set_language(b, hb_language_from_string("ar", -1));
  hb_buffer_set_cluster_level(b, HB_BUFFER_CLUSTER_LEVEL_MONOTONE_CHARACTERS);
  hb_buffer_add_utf16(b, text.utf16(), text.size(), 0, text.size());
  const hb_feature_t color{HB_TAG('t', 'j', 'w', 'd'), 0, 0, ~0u};
  hb_shape(font, b, &color, 1);
  unsigned n;
  const auto* info = hb_buffer_get_glyph_infos(b, &n);
  const auto* positions = hb_buffer_get_glyph_positions(b, nullptr);
  require(preview.glyphs.size() == n, "Same number of glyphs as untraced Arabic shaping");
  int pen = 0;
  for (unsigned i = 0; i < n; ++i) {
    const auto j = n - 1 - i;
    const auto& g = preview.glyphs.at(i);
    const auto& p = positions[j];
    pen -= p.x_advance;
    require(g.code == info[j].codepoint && g.cluster == info[j].cluster && g.x == pen + p.x_offset &&
                g.y == p.y_offset && g.advance == p.x_advance &&
                g.parameters == layout.glyphParameters(info[j]),
            "Tracing must preserve native positions, clusters and axes");
  }
  hb_buffer_destroy(b);
  hb_font_destroy(font);
}
QList<QString> v4Pages(const QString& path) {
  auto db = QSqlDatabase::addDatabase("QSQLITE", "v4Corpus");
  db.setConnectOptions("QSQLITE_OPEN_READONLY");
  db.setDatabaseName(path);
  require(db.open(), "Open the V4 proof corpus");
  std::vector<digitalkhatt::MushafWordRow> rows;
  {
    QSqlQuery q(db);
    require(q.exec("SELECT page,line,type,w.dk_v2 FROM qpc_v4_layout l LEFT JOIN words w ON "
                   "l.type='ayah' AND w.word_number_all BETWEEN l.range_start AND l.range_end "
                   "ORDER BY page,line,word_number_all"),
            "Read source text in the editor's order");
    while (q.next())
      rows.push_back({q.value(0).toInt(), q.value(1).toInt(), q.value(2).toString().toStdString(),
                      q.value(3).toString().toStdU16String()});
  }
  db.close();
  db = {};
  QSqlDatabase::removeDatabase("v4Corpus");
  QList<QString> pages;
  for (const auto& page : digitalkhatt::assembleMushafText(rows, "dk_v2"))
    pages.append(QString::fromStdU16String(page));
  return pages;
}
void testUnsavedClose(const QFileInfo& project, const QString& word) {
  auto db = QSqlDatabase::addDatabase("QSQLITE");
  db.setConnectOptions("QSQLITE_OPEN_READONLY");
  db.setDatabaseName(project.dir().absoluteFilePath("../visualmetafont/src/Resources/quran-data.sqlite"));
  require(db.open(), "Open the layout database");
  Font font;
  require(font.loadFile(project.absoluteFilePath()), "Load the editor font");
  QApplication::restoreOverrideCursor();
  for (auto* glyph : font.glyphs) glyph->getEdge();
  QPointer<LayoutWindow> layout = new LayoutWindow(&font);
  layout->show();
  for (const auto* policy : {"stretchPolicy", "shrinkPolicy"}) {
    auto* combo = control<QComboBox>(*layout, policy);
    const auto label = combo->currentText();
    const QString suffix = " (default)";
    require(label.endsWith(suffix) && label.size() > suffix.size() && combo->currentData().toString().isEmpty(),
            "Show the default policy name without setting an override");
    require(combo->findText(label.left(label.size() - suffix.size())) < 0,
            "Do not repeat the default as a separate named policy");
    require(combo->findData("none") > 0, "Keep the none override available for both Madina policies");
  }
  auto* tree = control<QTreeWidget>(*layout, "layoutLookupTree");
  auto matches = tree->findItems("joinedsmallletters", Qt::MatchExactly | Qt::MatchRecursive);
  require(!matches.isEmpty(), "Find the lookup in the Layout window");
  tree->itemDoubleClicked(matches.front(), 0);
  QPointer<QMainWindow> inspector = control<QMainWindow>(*layout, "lookupEditor.joinedsmallletters");
  auto* history = control<QUndoStack>(*layout, "lookupAdjustmentUndo");
  control<QLineEdit>(*inspector, "proofText")->setText(word);
  control<QPushButton>(*inspector, "inspectProofText")->click();
  settle([&] { return control<QComboBox>(*inspector, "patternAttachment")->count() > 0; },
         "Select an attachment in the Layout inspector");
  for (auto* button : inspector->findChildren<QToolButton*>())
    if (button->text() == "→") button->click();
  require(!history->isClean() && layout->isWindowModified(), "Stage an unsaved lookup adjustment");
  inspector->close();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  require(!inspector && !history->isClean(), "Closing only the inspector keeps the layout edit");
  history->undo();
  require(!layout->isWindowModified(), "Undo remains available after closing the inspector");
  history->redo();
  tree->itemDoubleClicked(matches.front(), 0);
  inspector = control<QMainWindow>(*layout, "lookupEditor.joinedsmallletters");
  require(inspector->isWindowModified(), "Reopening the inspector sees the pending adjustment");
  layout->close();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  require(!layout && !inspector, "Close both windows with a dirty undo stack");
}
}  // namespace
int main(int argc, char** argv) {
  QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
  QApplication app(argc, argv);
  if (argc < 3) return 2;
  try {
    QTemporaryDir tmp;
    require(tmp.isValid(), "Create temporary directory");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.path());
    QCoreApplication::setOrganizationName("DigitalKhattTest");
    QCoreApplication::setApplicationName("LookupInspector");
    testReference(tmp.filePath("catalog.sqlite"));
    testHorizontalGaps();
    const QFileInfo project(argv[1]);
    QDir resources(argv[2]);
    MPFont font;
    QByteArray mp("MPGUI:=1;");
    for (auto name : {"mfplain.mp", "mpost.mp", "vmf.mp"}) mp += read(resources.filePath(name));
    mp += read(project.absoluteFilePath());
    const auto input = project.absoluteFilePath().toStdString();
    const auto parameterFile = project.dir().filePath("parameters.json");
    const auto originalParameters = read(parameterFile);
    app.setQuitOnLastWindowClosed(false);
    const QString word = QStringLiteral("ٱلسَّمَٰوَٰتِ");
    testUnsavedClose(project, word);
    require(read(parameterFile) == originalParameters, "Closing without Save leaves parameters intact");
    font.initialize(mp.toStdString(), input);
    digitalkhatt::project::ProjectGlyphSources::load(input).registerWith(font);
    OtLayout layout(&font, true, true);
    layout.useNormAxisValues = false;
    layout.loadLookupFile("features.fea");
    const QString line = QStringLiteral("قُلْ %1 إ\u034fِ").arg(word);
    LookupTextProof proof(layout, "joinedsmallletters");
    auto result = proof.shape(line);
    compareNative(layout, line, result.preview);
    require(result.preview.selectedLookupApplied && !result.preview.attachments.empty(),
            "Attested small alef has an actual contextual attachment");
    const auto a = result.preview.attachments.front();
    const auto& base = result.preview.glyphs.at(a.base);
    const auto& mark = result.preview.glyphs.at(a.mark);
    require(a.lookup != "joinedsmallletters" && result.affectedClusters.contains(mark.cluster),
            "Trace the leaf lookup and retain its word cluster");
    require(proof.shape(QStringLiteral("قُلْ")).affectedClusters.empty(),
            "A word without a joined small letter does not match");
    LookupTextProof leaf(layout, a.lookup);
    require(!leaf.shape(line).preview.attachments.empty(),
            "Opening the child directly finds the same real attachment");
    LookupTextProof joining(layout, "leftexpand.smallAlef");
    const auto substitution = joining.shape(line);
    compareNative(layout, line, substitution.preview);
    require(substitution.preview.selectedLookupApplied && substitution.preview.attachments.empty(),
            "Show a contextual width substitution without offering an unrelated anchor");
    LookupTextProof kerning(layout, "isolkern");
    const auto spacing = kerning.shape(QStringLiteral("وَٱللَّهُ"));
    require(spacing.preview.selectedLookupApplied && spacing.preview.attachments.empty(),
            "A kerning lookup cannot edit another lookup's mark");
    const auto name = layout.glyphNamePerCode.at(base.code);
    const auto naturalWidth = base.parameters.lefttatweel;
    const auto& range = layout.expandableGlyphs.at(name);
    for (double delta : {-1., 1.}) {
      GlyphParameters change;
      change.lefttatweel = delta;
      auto varied = proof.shape(line, ProofWidth{base.cluster, base.code, 0, change}).preview;
      require(varied.glyphs.at(a.base).parameters.lefttatweel ==
                  std::clamp(naturalWidth + delta, range.minLeft, range.maxLeft),
              "Vary the selected instance relative to its contextual width within the font limits");
      require(!varied.attachments.empty(), "Attachment survives the width test");
    }
    // Two open inspectors can hold fonts from the same pre-edit face.
    // Refresh through one and verify the other picks up the replacement.
    const AnchorTarget target{a.lookup, a.markClass, name, a.subtable, AnchorRole::Base};
    const auto originalOffset = anchorAdjustment(layout, target);
    setAnchorAdjustment(layout, target, adjustmentForMove(layout, target, base.parameters, {17, -9}));
    const auto moved = proof.shape(line);
    require(moved.preview.glyphs.at(a.mark).x == mark.x + 17 &&
                moved.preview.glyphs.at(a.mark).y == mark.y - 9,
            "A text proof must use the edited anchor");
    const auto updatedLeaf = leaf.shape(line);
    require(updatedLeaf.preview.glyphs.at(a.mark).x == mark.x + 17,
            "A second inspector must follow the edited face");
    setAnchorAdjustment(layout, target, originalOffset);
    require(leaf.shape(line).preview.glyphs.at(a.mark).x == mark.x &&
                proof.shape(line).preview.glyphs.at(a.mark).y == mark.y,
            "Undo must refresh both proofs");
    layout.setLookupDisabled("joinedsmallletters", true);
    require(!proof.shape(line).preview.selectedLookupApplied, "A disabled lookup must leave the trace");
    layout.setLookupDisabled("joinedsmallletters", false);
    require(proof.shape(line).preview.selectedLookupApplied, "Re-enabling the lookup restores the trace");
    QUndoStack history;
    auto pages =
        v4Pages(project.dir().absoluteFilePath("../visualmetafont/src/Resources/quran-data.sqlite"));
    LookupPatternEditor editor(layout, "joinedsmallletters", &history, nullptr, pages, 17,
                               project.absolutePath(), "qpc_v4_layout");
    editor.resize(1450, 940);
    editor.show();
    auto* list = control<QListView>(editor, "proofWords");
    auto* scope = control<QComboBox>(editor, "anchorEditScope");
    auto* status = control<QLabel>(editor, "patternAppliedStatus");
    auto* view = control<QGraphicsView>(editor, "lookupPatternView");
    auto* select = control<QComboBox>(editor, "patternAttachment");
    const QString address = "Page 17 · Line 3 · Word 4";
    auto findWord = [&] {
      return list->model()->match(list->model()->index(0, 0), Qt::DisplayRole, address + " ", 1,
                                  Qt::MatchStartsWith);
    };
    auto* scanStatus = control<QLabel>(editor, "proofScanStatus");
    settle([&] { return !findWord().isEmpty() && scanStatus->text().contains("15 of 15"); },
           "Finish scanning V4 page 17");
    list->setCurrentIndex(findWord().front());
    require(select->count() > 0 && control<QLabel>(editor, "outlineClearances")->text().contains("waw"),
            "Measure across the join from meem to waw, skipping its vowels");
    const auto catalog = project.dir().absoluteFilePath("../medinamushafanalyzer/output/catalog.sqlite");
    if (QFileInfo::exists(catalog))
      require(control<QLabel>(editor, "proofReference")->text().contains("matched mark in teal"),
              "Show the assigned 1441 contour for the joined small alef");
    auto body = [&]() -> QGraphicsItem* {
      for (auto* item : view->scene()->items())
        if (item->data(0) == "lookupMarkBody") return item;
      throw std::runtime_error("Missing editable mark ink");
    };
    const auto original = body()->pos();
    {
      const auto selectedWord = *editor.selectedText();
      LookupPatternEditor child(layout, QString::fromStdString(a.lookup), &history, nullptr, pages, 1,
                                project.absolutePath(), "qpc_v4_layout");
      child.openExample(selectedWord);
      auto* childLookup = control<QComboBox>(child, "patternAttachment");
      settle(
          [&] {
            return child.selectedText() && child.selectedText()->ordinal == selectedWord.ordinal &&
                   childLookup->count() > 0;
          },
          "Follow the real word to its owning lookup");
    }
    auto* nudgeRight = [&] {
      for (auto* button : editor.findChildren<QToolButton*>())
        if (button->text() == "→") return button;
      throw std::runtime_error("No right nudge");
    }();
    for (int mode : {0, 1}) {
      scope->setCurrentIndex(mode);
      QTest::mouseClick(nudgeRight, Qt::LeftButton);
      require(body()->pos() == original + QPointF(1, 0),
              "Both edit scopes move the visible ink in the indicated direction");
      require(history.count() == 1, "One adjustment produces one undo action");
      history.undo();
      require(body()->pos() == original, "Undo restores exact positioning");
      history.redo();
      require(body()->pos() == original + QPointF(1, 0), "Redo restores the move");
      history.undo();
      history.clear();
      QGraphicsItem* ink = body();
      const QRectF bounds = ink->boundingRect();
      QPoint grab;
      for (int y = 1; y < 20 && grab.isNull(); ++y)
        for (int x = 1; x < 20 && grab.isNull(); ++x) {
          const QPointF local =
              bounds.topLeft() + QPointF(bounds.width() * x / 20, bounds.height() * y / 20);
          if (ink->contains(local)) grab = view->mapFromScene(ink->mapToScene(local));
        }
      require(!grab.isNull(), "Find a point inside the mark ink");
      auto* viewport = view->viewport();
      const auto destination = grab + QPoint(8, 0);
      QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, grab);
      QMouseEvent move(QEvent::MouseMove, destination, viewport->mapToGlobal(destination), Qt::NoButton,
                       Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(viewport, &move);
      QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, destination);
      QApplication::processEvents();
      require(history.count() == 1 && body()->pos().x() > original.x(),
              "Dragging ink right moves it right in either scope with one undo step");
      history.undo();
      history.clear();
      require(body()->pos() == original, "Undo a complete drag");
    }
    scope->setCurrentIndex(0);
    auto* shared = [&] {
      for (auto* button : editor.findChildren<QPushButton*>())
        if (button->text() == "Show shared anchor") return button;
      throw std::runtime_error("No shared anchor filter");
    }();
    const auto pageHits = list->model()->rowCount();
    QTest::mouseClick(shared, Qt::LeftButton);
    std::cout << "Page 17: " << pageHits << " matching words; filtered: " << list->model()->rowCount()
              << " (" << control<QLabel>(editor, "proofScopeCount")->text().toStdString() << ").\n";
    require(list->model()->rowCount() > 0 && list->model()->rowCount() <= pageHits,
            "Keep the selected example when filtering by adjustment key");
    QTest::mouseClick(shared, Qt::LeftButton);
    require(list->model()->rowCount() == pageHits, "Restore all page occurrences");
    list->setCurrentIndex(findWord().front());
    if (argc > 3) {
      // Reopen the page to show the current manuscript result in the proof.
      for (auto* button : editor.findChildren<QPushButton*>())
        if (button->text() == "Find on page") button->click();
      settle([&] { return !findWord().isEmpty() && scanStatus->text().contains("15 of 15"); },
             "Refresh the page proof");
      list->setCurrentIndex(findWord().front());
      QTest::qWait(40);
      require(editor.grab().save(argv[3]), "Save inspector preview");
    }
    control<QPushButton>(editor, "saveProofExample")->click();
    {
      LookupPatternEditor reopened(layout, "joinedsmallletters", &history, nullptr, pages, 17,
                                   project.absolutePath(), "qpc_v4_layout");
      require(control<QPushButton>(reopened, "recallProofExamples")->text().contains("(1)"),
              "A saved example survives closing and reopening the lookup");
    }
    auto* context = control<QCheckBox>(editor, "proofFullLine");
    context->setChecked(true);
    require(select->count() > 0 && control<QLabel>(editor, "proofReference")->text().contains("Full line"),
            "Inspect the original line while editing the selected word");
    context->setChecked(false);
    auto* text = control<QLineEdit>(editor, "proofText");
    text->setText(QStringLiteral("قُلْ"));
    QTest::mouseClick(control<QPushButton>(editor, "inspectProofText"), Qt::LeftButton);
    settle([&] { return list->model()->rowCount() == 1 && status->text().contains("no observed effect"); },
           "Show a nonmatching word without retaining a stale target");
    require(!scope->isEnabled() && !select->count(),
            "An unrelated word cannot edit the previous attachment");
    control<QPushButton>(editor, "recallProofExamples")->click();
    settle([&] { return !findWord().isEmpty() && select->count() > 0; },
           "Reopen a saved word with its shaping context and manuscript address");
    text->setText(
        QString::fromStdU16String(digitalkhatt::splitMushafLines(pages.at(16).toStdU16String()).at(2)));
    control<QPushButton>(editor, "inspectProofText")->click();
    settle([&] { return list->model()->rowCount() > 3; }, "Inspect complete supplied Arabic");
    const auto custom =
        list->model()->match(list->model()->index(0, 0), Qt::DisplayRole, word, 1, Qt::MatchContains);
    require(!custom.isEmpty(), "Retain supplied word and context");
    list->setCurrentIndex(custom.front());
    shared->click();
    require(list->model()->rowCount() == 1 && select->count() > 0,
            "Exclude supplied words without the same effective anchor");
    shared->click();
    const auto corpusFile = tmp.filePath("arabic.txt");
    {
      QFile words(corpusFile);
      require(words.open(QIODevice::WriteOnly), "Create a UTF-8 proof corpus");
      words.write((line + "\n" + QStringLiteral("عَٰهَدُوا۟")).toUtf8());
    }
    QTimer::singleShot(0, &editor, [&] {
      if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
        dialog->selectFile(corpusFile);
        QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
      }
    });
    control<QPushButton>(editor, "openProofFile")->click();
    settle([&] { return scanStatus->text().contains("2 of 2") && list->model()->rowCount() == 2; },
           "Find both joined forms in an independently supplied UTF-8 corpus");
    if (argc > 3) {
      control<QSpinBox>(editor, "proofPage")->setValue(15);
      for (auto* button : editor.findChildren<QPushButton*>())
        if (button->text() == "Find on page") button->click();
      settle([&] { return control<QPushButton>(editor, "stopLookupScan")->isHidden(); }, "Scan V4 page 15");
      const auto witnesses = list->model()->match(list->model()->index(0, 0), Qt::DisplayRole,
                                                  "Page 15 · Line 12 · Word 2 ", 1, Qt::MatchStartsWith);
      require(!witnesses.isEmpty(), "Find the joined alef before medial heh");
      list->setCurrentIndex(witnesses.front());
      if (QFileInfo::exists(catalog))
        require(control<QLabel>(editor, "proofReference")->text().contains("matched mark in teal"),
                "Identify the actual mark before medial heh");
      const auto output = QFileInfo(argv[3]).dir().filePath("joined-before-heh.png");
      QTest::qWait(40);
      require(editor.grab().save(output), "Save the second manuscript proof");
    }
    if (argc > 4 && QByteArray(argv[4]) == "--full") {
      QElapsedTimer elapsed;
      elapsed.start();
      for (auto* button : editor.findChildren<QPushButton*>())
        if (button->text() == "Scan all pages") button->click();
      auto* stop = control<QPushButton>(editor, "stopLookupScan");
      settle([&] { return stop->isHidden(); }, "Finish the complete V4 corpus scan", 120000);
      require(scanStatus->text().contains("9046 of 9046"), "Scan every line of the V4 layout");
      require(!scanStatus->text().contains("errors"), "Every V4 line shaped successfully");
      std::cout << "Complete V4 scan: " << scanStatus->text().toStdString() << " in "
                << elapsed.elapsed() / 1000. << " seconds.\n";
    }
    control<QPushButton>(editor, "attachmentCoverage")->click();
    auto* coverage = control<QTreeWidget>(editor, "coverageRows");
    int exercised = 0;
    for (int i = 0; i < coverage->topLevelItemCount(); ++i)
      exercised += coverage->topLevelItem(i)->text(3).toInt() > 0;
    require(exercised > 0 && exercised <= coverage->topLevelItemCount(),
            "Compare observations with declared attachment classes");
    std::cout << "Observed attachment classes: " << exercised << "/" << coverage->topLevelItemCount()
              << ".\n";
    coverage->window()->close();
    auto* tabs = control<QTabWidget>(editor, "lookupSources");
    tabs->setCurrentIndex(1);
    require(control<QComboBox>(editor, "rulePatternSelector")->count() > 1,
            "Keep compiled rule combinations available");
    require(read(parameterFile) == originalParameters,
            "Proofing, temporary edits and undo must leave the font file intact");
    std::cout << "Native text, owner, widths, manuscript units, both edit scopes and undo verified.\n";
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
