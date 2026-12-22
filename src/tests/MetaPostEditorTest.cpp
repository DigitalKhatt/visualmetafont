#include <QtWidgets>
#include <QtTest/QTest>
#include <algorithm>
#include <iostream>
#include <memory>
#include <stdexcept>
#include "metaposteditor.hpp"
#include "font.hpp"
#include "glyph.hpp"
#include "glyphwindow.h"
#include "glyphview.hpp"
#include "pairitem.hpp"
#include "knotitem.hpp"
#include "sourcelinks.hpp"

static void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}
static void write(const QString& path, const QByteArray& data) {
  QFile file(path);
  require(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "Write fixture");
}
static void replace(QPlainTextEdit* edit, const QString& from, const QString& to) {
  auto cursor = edit->document()->find(from);
  require(!cursor.isNull(), "Find text to edit");
  cursor.insertText(to);
  edit->setTextCursor(cursor);
}
static QColor colourAt(QTextDocument* document, int block, int position) {
  for (const auto& format : document->findBlockByNumber(block).layout()->formats())
    if (position >= format.start && position < format.start+format.length)
      return format.format.foreground().color();
  return {};
}
static QStringList linkedSource(QPlainTextEdit* code) {
  QStringList spans;
  for (const auto& selection:code->extraSelections())
    if (selection.format.property(QTextFormat::UserProperty)=="sourceDeclaration") spans.append(selection.cursor.selectedText());
  return spans;
}
static QGraphicsItem* itemWithKey(GlyphScene* scene,const QString& key,const QString& tag={}) {
  for (auto* item:scene->items())
    if (item->data(SourceLinks::KeysRole).toStringList().contains(key) && (tag.isEmpty() || item->data(0).toString()==tag)) return item;
  return nullptr;
}
static void sourceIndex() {
  const QString source=R"(z.p = (1,2);
pair indirect;
indirect := z.p;
% setMarkAnchor(commented,z.p);
message "setMarkAnchor(string,z.p);";
setCursiveAnchor(join,z.p,EntryAnchorRTL);
setMarkAnchor(curried)(z.p);
setCursiveAnchor(exit)(z.p)(ExitAnchorRTL);
setMarkAnchor(top,marksPoint(indirect,(0,0)));
%%beginpaths
fill (0,0) .. controls (1,2) and (3,4) .. (20,0) -- cycle;
fill (0,0) -- (20,0) -- cycle;
%%endpaths
)";
  const QMap<int,QSet<int>> topology{{0,{0,1}},{1,{0,1}}};
  const auto declarations=SourceLinks::declarations(source,topology);
  const auto find=[&](const QString& key) {
    for (const auto& d:declarations) if (d.key==key) return d;
    throw std::runtime_error(("Missing source link: "+key).toStdString());
  };
  require(find(SourceLinks::anchorKey("join",4)).key=="anchor:4:join", "RTL cursive anchor type is part of its identity");
  require(find(SourceLinks::anchorKey("curried",1)).related.contains(SourceLinks::parameterKey("z.p")) &&
      find(SourceLinks::anchorKey("exit",5)).related.contains(SourceLinks::parameterKey("z.p")), "Separate MetaPost argument groups resolve to the same anchor identities");
  require(find(SourceLinks::anchorKey("top",1)).related.contains(SourceLinks::parameterKey("z.p")), "Follow indirect anchor parameter dependencies");
  for (const auto& d:declarations)
    require(d.key!=SourceLinks::anchorKey("commented",1) && d.key!=SourceLinks::anchorKey("string",1), "Ignore declarations inside comments and strings");
  const auto a=find(SourceLinks::pointKey(0,0)), b=find(SourceLinks::pointKey(1,0));
  require(a.begin!=b.begin && source.mid(a.begin,a.end-a.begin)==source.mid(b.begin,b.end-b.begin), "Repeated coordinates use path identities");
  const auto right=find(SourceLinks::pointKey(0,0,"right")), left=find(SourceLinks::pointKey(0,1,"left"));
  require(source.mid(right.begin,right.end-right.begin)=="(1,2)" && source.mid(left.begin,left.end-left.begin)=="(3,4)", "Map individual control expressions");
  MetaPostEditor editor;
  editor.initializeSource(source);
  editor.setPointTopology(topology);
  const auto parameter = SourceLinks::parameterKey("z.p");
  require(editor.highlightDeclarations({{right.key, parameter}, {SourceLinks::pointKey(1,1,"right")},
      {SourceLinks::pointKey(9,0), parameter}, {SourceLinks::pointKey(9,1), parameter}}), "Resolve a mixed selection");
  const auto spans = linkedSource(editor.textEdit());
  require(spans.size() == 3 && spans.contains("(1,2)") && spans.contains("(20,0)") && spans.contains("z.p = (1,2);"),
      "Each item gets its best declaration and a shared fallback is highlighted once");
  auto changed=source; changed.replace("fill (0,0) -- (20,0) -- cycle", "fill (0,0) -- (20,0) -- (30,0) -- cycle");
  for (const auto& d:SourceLinks::declarations(changed,topology))
    require(!d.key.startsWith("point:1:"), "An unexecuted topology change cannot select a different rendered point");
}
static void standalone() {
  MetaPostEditor editor;
  editor.resize(900,700); editor.show();
  auto* code = editor.textEdit();
  editor.initializeSource("alpha Alpha alphabet\nalpha\n");
  editor.showReplace();
  auto* find = editor.findChild<QLineEdit*>("findText");
  auto* replacement = editor.findChild<QLineEdit*>("replacementText");
  auto* words = editor.findChild<QCheckBox*>("wholeWords");
  auto* matchCase = editor.findChild<QCheckBox*>("matchCase");
  find->setText("alpha");
  code->moveCursor(QTextCursor::Start);
  editor.findNext(); require(code->textCursor().selectionStart() == 0, "Find first match");
  editor.findNext(); require(code->textCursor().selectionStart() == 6, "Case insensitive next match");
  editor.findPrevious(); require(code->textCursor().selectionStart() == 0, "Previous match");
  editor.findPrevious(); require(code->textCursor().selectionStart() == 21, "Previous wraps");
  words->setChecked(true); matchCase->setChecked(true);
  replacement->setText("beta");
  editor.replaceAll();
  require(editor.toPlainText() == "beta Alpha alphabet\nbeta\n", "Replace all respects case and whole words");
  code->undo(); require(editor.toPlainText() == "alpha Alpha alphabet\nalpha\n", "Replace all is one undo step");
  code->redo(); require(editor.toPlainText().startsWith("beta"), "Replace all redo");
  editor.showFind(); find->setText("missing"); editor.findNext();
  find->setText("beta"); replacement->setText("gamma");
  code->moveCursor(QTextCursor::Start); editor.findNext(); editor.replaceOne();
  require(editor.toPlainText().startsWith("gamma Alpha"), "Replace selected occurrence");
  code->undo(); require(editor.toPlainText().startsWith("beta Alpha"), "Single replacement Undo");
  require(editor.findChild<QLabel*>("codeState")->text().contains("Unexecuted"), "Draft status visible");
  require(editor.findChild<QWidget*>("lineNumberArea")->width() > 0, "Line number gutter present");
  QString many;
  for (int i=0; i<150; ++i) many += QString("line %1\n").arg(i);
  editor.initializeSource(many);
  QApplication::processEvents();
  code->moveCursor(QTextCursor::End); code->ensureCursorVisible();
  QApplication::processEvents();
  require(code->verticalScrollBar()->value() > 0, "Editor scrolls long source");
  require(editor.findChild<QWidget*>("lineNumberArea")->width() > code->fontMetrics().horizontalAdvance("999"),
      "Gutter grows for three digit line numbers");

  editor.initializeSource("% fill 123\nsetMarkAnchor(marks_topmarks,z.marktop);\nmessage \"% fill 123\";\nx := .5 .. 20;\nbtex\nhello % TeX\netex\n");
  QApplication::processEvents();
  const auto comment = colourAt(code->document(),0,0);
  const auto command = colourAt(code->document(),1,0);
  const auto parameter = colourAt(code->document(),1,30);
  const auto string = colourAt(code->document(),2,9);
  require(comment.isValid() && command.isValid() && parameter.isValid() && string.isValid(), "Syntax categories are highlighted");
  require(comment != command && string != comment && parameter != command, "Comments, strings, commands and parameters differ");
  require(colourAt(code->document(),2,18) == string, "Percent inside string is not a comment");
  require(colourAt(code->document(),5,0) == string, "Embedded TeX retains state across lines");
  require(!code->document()->isUndoAvailable() && !editor.hasPendingChanges(), "Highlighting never changes text or undo");

  const QString base = "header\nz.point = (10,20);\nbody A\nfooter\n";
  editor.initializeSource(base);
  replace(code,"body A","body B");
  auto selection = code->document()->find("body B"); code->setTextCursor(selection);
  const int cursor = selection.position(), anchor = selection.anchor();
  const auto drawing = QString(base).replace("(10,20)","(30,40)");
  for (int x = 11; x < 30; ++x)
    editor.synchronizeSource(QString(base).replace("(10,20)", QString("(%1,20)").arg(x)));
  editor.synchronizeSource(drawing);
  require(editor.toPlainText() == QString(drawing).replace("body A","body B"), "Merge disjoint graphical and unexecuted code edits");
  require(!editor.hasConflict() && editor.hasPendingChanges(), "Merged draft remains unexecuted");
  require(code->textCursor().position() == cursor && code->textCursor().anchor() == anchor, "Preserve selection outside changed lines");
  code->undo(); require(editor.toPlainText() == QString(base).replace("body A","body B"), "Undo all drawing updates since typing in one step");
  code->undo(); require(editor.toPlainText() == base, "Previous typing undo survives synchronization");
  code->redo(); code->redo();
  editor.synchronizeSource(base);
  require(editor.toPlainText() == QString(base).replace("body A","body B"), "Graphical undo preserves pending draft");
  const auto typed = editor.toPlainText();
  editor.synchronizeSource(base);
  require(editor.toPlainText() == typed, "Repeated notifications leave draft intact");

  editor.initializeSource(base);
  replace(code,"(10,20)","(12,24)");
  const auto draft = editor.toPlainText();
  const int undoSteps = code->document()->availableUndoSteps();
  editor.synchronizeSource(drawing);
  require(editor.hasConflict() && editor.toPlainText() == draft, "Conflicting draft is never overwritten");
  require(code->document()->availableUndoSteps() == undoSteps, "Conflict leaves text undo untouched");
  editor.useDrawing();
  require(!editor.hasConflict() && !editor.hasPendingChanges() && editor.toPlainText() == drawing, "Choose drawing explicitly");
  code->undo(); require(editor.toPlainText() == draft, "Discarded conflict draft remains recoverable through Undo");
  editor.synchronizeSource(drawing);
  editor.keepDraft(); require(!editor.hasConflict() && editor.toPlainText() == draft, "Choose draft explicitly");

  // Boundary cases exercise insertion/deletion at EOF and around blank lines.
  const QStringList examples{"", "a", "a\n", "a\nb", "a\nb\n", "\na\n", "a\n\nb\n", "a\nβ\nب"};
  for (const auto& before : examples) for (const auto& after : examples) {
    editor.initializeSource(before); editor.synchronizeSource(after);
    require(editor.toPlainText() == after && !editor.hasConflict(), "Exact synchronization including EOF and Unicode");
    if (before != after) { code->undo(); require(editor.toPlainText() == before, "Exact synchronization Undo"); }
  }
  for (int seed=0; seed<40; ++seed) {
    QString before, after;
    for (int i=0; i<30; ++i) {
      before += QString("line %1\n").arg(i);
      if ((i+seed)%7 == 0) after += "inserted\n";
      if ((i+seed)%5 != 0) after += QString("line %1%2\n").arg(i).arg((i+seed)%3 ? "" : " changed");
    }
    editor.initializeSource(before); editor.synchronizeSource(after);
    require(editor.toPlainText() == after, "Multiple separated insertion/deletion/replacement edits");
    code->undo(); require(editor.toPlainText() == before, "Multiple synchronized edits undo atomically");
  }
}
static void previewDependencies() {
  QTemporaryDir temporary;
  const QDir dir(temporary.path());
  write(dir.filePath("test.mp"), "lineheight:=88;penwidth:=88;nuqta:=123.2;\n");
  write(dir.filePath("font-project.json"), R"({
    "schemaVersion":2, "groups":[], "glyphGroups":{},
    "internalParameters":[{"key":"weight","label":"Weight","metaPostIndex":37,
      "min":100,"default":400,"max":900,"metaPostMapping":"absolute"}]
  })");
  write(dir.filePath("glyphs.mp"), R"(defchar(proof.base,101,300,-1,-1);
%%beginbody
numeric extent;
extent := if known params37: 100 + params37 else: 20 fi;
fill unitsquare xscaled (extent + 25lefttatweel) yscaled 40;
savepicture:=1;
enddefchar;
defchar(proof.component,102,300,-1,-1);
%%beginbody
draw proof.base.pic;
savepicture:=1;
enddefchar;
defchar(proof.composite,103,300,-1,-1);
%%beginbody
draw proof.component.pic;
enddefchar;
)");
  Font font;
  require(font.loadFile(dir.filePath("test.mp")), "load variation dependencies");
  QApplication::restoreOverrideCursor();
  auto* base = font.glyphperName.value("proof.base");
  auto* composite = font.glyphperName.value("proof.composite");
  require(base && composite, "find proof glyphs");
  QString error;
  auto sample = font.previewGlyph(base, base->name(), base->source(), {{"lefttatweel", 1}}, &error);
  require(sample && Glyph::getPath(sample.get()).boundingRect().width() == 125, "apply the requested sample coordinate");
  sample = font.previewGlyph(composite, composite->name(), composite->source(), {}, &error);
  require(sample && Glyph::getPath(sample.get()).boundingRect().width() == 100,
          "initialize nested component pictures in source order at the mapped project defaults");
}

static void checkOpeningSliders(const GlyphWindow& window) {
  auto* properties = window.findChild<QDockWidget*>("glyphPropertiesDock");
  require(properties, "glyph window has a Properties dock");
  auto* scroll = qobject_cast<QScrollArea*>(properties->widget());
  auto* details = properties->findChild<QToolButton*>("toggleGlyphDetails");
  require(scroll && details && !details->isChecked(), "glyph details are closed on opening");
  const auto sliders = properties->findChildren<QSlider*>("axisSlider");
  require(!sliders.isEmpty() && QTest::qWaitFor([&] {
    if (scroll->verticalScrollBar()->value() != 0) return false;
    return std::all_of(sliders.begin(), sliders.end(), [&](QSlider* slider) {
      const QRect bounds(slider->mapTo(scroll->viewport(), {}), slider->size());
      return !slider->visibleRegion().isEmpty() && scroll->viewport()->rect().contains(bounds);
    });
  }), "each project slider is visible without scrolling when the glyph window opens");
}

static void openMadinaProperties(const QString& fontPath) {
  Font font;
  require(font.loadFile(fontPath), "load Madina for the Properties dock");
  QApplication::restoreOverrideCursor();
  for (const QString name : {"qaf.isol", "behshape.isol"}) {
    auto* glyph = font.glyphperName.value(name);
    require(glyph, "open Madina isolated glyph");
    GlyphWindow window(glyph);
    if (name == "qaf.isol") {
      window.showMaximized();
    } else {
      window.resize(1200, 780);
      window.show();
    }
    checkOpeningSliders(window);
  }
}

static void editAndProof() {
  QTemporaryDir temporary;
  QDir dir(temporary.path());
  write(dir.filePath("test.mp"), "lineheight:=88;penwidth:=88;nuqta:=123.2;showAnchors:=0;boolean liveFault;liveFault:=false;\n");
  write(dir.filePath("glyphs.mp"), R"(defchar(edit.test,123,300,-1,-1);
%%beginverbatim
pair editRange;
editRange := (-1.5,1.5);
glyphParamRange[0] := editRange shifted (0,lefttatweel);
save params;
params0 := max(xpart editRange,min(ypart editRange,lefttatweel));
%%endverbatim
%%beginpaths
fill liii0((0,0),(30,0),(-20,0))--(100,0)--(0,100)--cycle;
fill (150,20)--(250,20)--(150,100)--cycle;
%%endpaths
%%beginbody
% tail
enddefchar;
)");
  Font font;
  require(font.loadFile(dir.filePath("test.mp")), "load editing fixture");
  QApplication::restoreOverrideCursor();
  auto* glyph = font.glyphs.first();
  auto* window = new GlyphWindow(glyph);
  window->resize(1200, 780);
  window->show(); QApplication::processEvents();
  checkOpeningSliders(*window);
  auto* editor = window->findChild<MetaPostEditor*>();
  auto* view = window->findChild<GlyphView*>();
  auto* scene = view->getScene();
  const auto original = glyph->source();
  const auto outline = glyph->getPath();
  auto* stack = glyph->undoStack();
  const auto axis = font.project.internalParameters().first();
  require(glyph->parameterRange(axis) == qMakePair(-1.5, 1.5), "Slider reads the shipped bounds");
  glyph->setProperty(axis.key.toUtf8(), QVariant::fromValue(Glyph::AxisType{0.5}));
  require(glyph->parameterRange(axis) == qMakePair(-1.5, 1.5), "Slider uses the neutral glyph limits at other coordinates");
  glyph->setProperty(axis.key.toUtf8(), QVariant::fromValue(Glyph::AxisType{axis.defaultValue}));
  const auto right = font.project.internalParameters().at(1);
  require(glyph->parameterRange(right) == qMakePair(right.defaultValue, right.defaultValue),
          "A glyph that declares only left tatweel locks right tatweel");
  auto* compare = window->findChild<QCheckBox*>("compareGlyphVariations");
  auto* proofDock = window->findChild<QDockWidget*>("Path");
  proofDock->setFloating(true); proofDock->resize(720, 240); proofDock->show();
  compare->setChecked(true);
  proofDock->grab();
  QString error;
  auto narrow = font.previewGlyph(glyph, glyph->name(), original, {{axis.key,-1.5}}, &error);
  require(bool(narrow), "narrow proof");
  const auto narrowOutline = Glyph::getPath(narrow.get());
  auto wide = font.previewGlyph(glyph, glyph->name(), original, {{axis.key,1.5}}, &error);
  require(wide && narrowOutline == Glyph::getPath(narrow.get()) && narrowOutline != Glyph::getPath(wide.get()) && glyph->getPath() == outline &&
          glyph->axis(axis.key) == 0 && !font.hasSourceChanges() && stack->count() == 0,
          "proofing preserves the drawing, axes, saved state and undo");
  compare->setChecked(false);
  const auto select = [&](int path) {
    auto* item = itemWithKey(scene, SourceLinks::pointKey(path, 0));
    require(item, "select source knot"); item->setSelected(true); return item;
  };
  view->setFocus();
  auto* a = select(0); auto* b = select(1);
  const auto point = [&](int path, int slot = 0) { return glyph->controlledPaths[path][0]->expr->constantValue(slot).toPointF(); };
  const QPointF p = point(0), q = point(1);
  QTest::keyClick(view, Qt::Key_Right);
  require(point(0) == p + QPointF(1,0) && point(1) == q + QPointF(1,0) && stack->index() == 1,
      "one-unit group nudge is one undo command");
  QTest::keyClick(view, Qt::Key_Up, Qt::ShiftModifier);
  require(point(0) == p + QPointF(1,10) && point(1) == q + QPointF(1,10) && stack->index() == 2,
      "shift nudge uses ten font units and positive Y points up");
  window->findChild<QAction*>("alignKnotsHorizontally")->trigger();
  require(qAbs(a->scenePos().y() - b->scenePos().y()) < .001 && stack->index() == 3, "align both Y coordinates");
  window->findChild<QAction*>("alignKnotsVertically")->trigger();
  require(qAbs(a->scenePos().x() - b->scenePos().x()) < .001 && stack->index() == 4, "align both X coordinates");
  stack->setIndex(0);
  require(glyph->source() == original, "group undo restores the exact source");
  b->setSelected(false);
  const auto delta = point(0,1);
  QTest::keyPress(view, Qt::Key_F1); QTest::keyClick(view, Qt::Key_Left); QTest::keyRelease(view, Qt::Key_F1);
  require(point(0) == p && point(0,1) == delta - QPointF(1,0), "nudge the chosen interpolation argument");
  stack->undo(); stack->clear();
  scene->setLayerLocked(scene->pictureName(), true); QTest::keyClick(view, Qt::Key_Left);
  require(glyph->source() == original && stack->count() == 0, "locked layer ignores keyboard edits");
  scene->setLayerLocked(scene->pictureName(), false);
  QString bad = original;
  const int secondFill = bad.indexOf("fill\n", bad.indexOf("fill\n")+1);
  require(secondFill > 0, "find second contour");
  bad.insert(secondFill, ";\n");
  editor->textEdit()->setPlainText(bad); window->executeCommands();
  require(glyph->source() == original && glyph->getPath() == outline && editor->toPlainText() == bad &&
          editor->hasPendingChanges() && stack->count() == 0 &&
          editor->textEdit()->textCursor().blockNumber() == bad.left(secondFill).count('\n'), "parser failure preserves draft and selects failing line");
  auto runtime = original; runtime.replace("% tail", "errmessage \"VMF runtime rejection\";");
  editor->textEdit()->setPlainText(runtime); window->executeCommands();
  require(editor->toPlainText() == runtime && editor->hasPendingChanges() && glyph->getPath() == outline &&
          glyph->source() == original && stack->count() == 0 &&
          editor->textEdit()->textCursor().blockNumber() == runtime.left(runtime.indexOf("errmessage")).count('\n'),
          "MetaPost failure preserves the last good model and locates the failing macro statement");
  font.executeMetaPost("liveFault:=true;");
  auto liveFault = original; liveFault.replace("% tail", "if liveFault: errmessage \"live error\"; fi;");
  editor->textEdit()->setPlainText(liveFault); window->executeCommands();
  require(editor->toPlainText() == liveFault && editor->hasPendingChanges() && stack->count() == 0 &&
          glyph->source() == original && glyph->getPath() == outline, "a failure specific to the live interpreter rolls back");
  auto valid = original; valid.replace("% tail", "% corrected draft");
  editor->textEdit()->setPlainText(valid); window->executeCommands();
  require(!editor->hasPendingChanges() && glyph->source().contains("corrected draft") && stack->count() == 1,
      "corrected draft executes after a runtime error");
  QTimer::singleShot(0, [] { qobject_cast<QMessageBox*>(QApplication::activeModalWidget())->button(QMessageBox::Discard)->click(); });
  require(window->close() && !font.hasSourceChanges() && glyph->source() == original, "glyph window Discard reverts executed edits");
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  auto* created = font.duplicateGlyph(glyph, "new.unsaved");
  require(created, "duplicate before closing its glyph window");
  QPointer<Glyph> temporaryGlyph(created);
  auto* newWindow = new GlyphWindow(created); newWindow->show(); QApplication::processEvents();
  QTimer::singleShot(0, [] { qobject_cast<QMessageBox*>(QApplication::activeModalWidget())->button(QMessageBox::Discard)->click(); });
  require(newWindow->close() && !temporaryGlyph && !font.hasSourceChanges(), "discard unsaved duplicate from its window");
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

static void executeHistory() {
  QTemporaryDir temporary;
  const QDir dir(temporary.path());
  write(dir.filePath("test.mp"), "lineheight:=88;penwidth:=88;nuqta:=123.2;\n");
  write(dir.filePath("glyphs.mp"), R"(defchar(history.test,123,300,-1,-1);
%%beginparams
z.p = (180,100);
%%beginpaths
fill (0,0)--(180,0)--z.p--(0,100)--cycle;
%%endpaths
enddefchar;
)");
  Font font;
  require(font.loadFile(dir.filePath("test.mp")), "Load history fixture");
  QApplication::restoreOverrideCursor();
  auto* glyph = font.glyphs.first();
  auto* stack = glyph->undoStack();
  GlyphWindow window(glyph);
  window.show(); window.activateWindow();
  auto* editor = window.findChild<MetaPostEditor*>();
  auto* code = editor->textEdit();
  auto* execute = window.findChild<QPushButton*>("executeCode");
  auto* scene = window.findChild<GlyphView*>()->getScene();
  // On macOS clicking Execute can leave keyboard focus in the source editor.
  execute->setFocusPolicy(Qt::NoFocus);
  code->setFocus(); QApplication::processEvents();
  const auto contour = [&] {
    for (auto* item : scene->items())
      if (auto* path = dynamic_cast<QGraphicsPathItem*>(item);
          path && dynamic_cast<ContourItem*>(path->parentItem()) && !path->path().isEmpty())
        return path->path();
    throw std::runtime_error("No displayed contour");
  };
  const auto original = contour();
  replace(code, "(180,100)", "(180,140)");
  QTest::mouseClick(execute, Qt::LeftButton);
  const auto first = contour();
  require(first != original && stack->index() == 1, "Execute updates the visible outline");
  replace(code, "(180,140)", "(180,190)");
  QTest::mouseClick(execute, Qt::LeftButton);
  const auto second = contour();
  require(code->hasFocus() && second != first && stack->index() == 2, "Execute twice with code focus");
  QTest::keySequence(code, QKeySequence::Undo);
  require(contour() == first && stack->index() == 1 && !editor->hasPendingChanges(),
          "Undo after Execute restores the first contour and source together");
  QTest::keySequence(code, QKeySequence::Undo);
  require(contour() == original && stack->index() == 0 && !window.isWindowModified(),
          "Two executed edits take exactly two undos");
  QTest::keySequence(code, QKeySequence::Undo);
  require(!editor->hasPendingChanges() && stack->count() == 2, "Undo stops at the original source");
  QTest::keySequence(code, QKeySequence::Redo);
  QTest::keySequence(code, QKeySequence::Redo);
  require(contour() == second && stack->index() == 2 && !editor->hasPendingChanges(),
          "Redo restores the executed contour and code");
  replace(code, "(180,190)", "(180,220)");
  QTest::keySequence(code, QKeySequence::Undo);
  require(!editor->hasPendingChanges() && stack->index() == 2 && contour() == second,
          "Undo stops at the executed version when reverting typing");
  QTest::keySequence(code, QKeySequence::Redo);
  require(editor->toPlainText().contains("(180,220)") && contour() == second,
          "Redo restores an unexecuted draft without changing the contour");
  QTest::keySequence(code, QKeySequence::Undo);

  // Simulate the merged property updates from one continuous drag.
  for (int y = 191; y <= 220; ++y)
    glyph->setPropertyWithUndo("z.p", QPointF(180, y), y != 191);
  require(stack->count() == 3 && contour() != second && !editor->hasPendingChanges() &&
          !code->document()->isUndoAvailable(), "Drag updates do not accumulate in text history");
  QTest::keySequence(code, QKeySequence::Undo);
  require(stack->index() == 2 && contour() == second && !editor->hasPendingChanges(),
          "One Undo restores the contour before the drag");
  QAction* undo = nullptr;
  for (auto* action : window.findChildren<QAction*>())
    if (action->shortcut() == QKeySequence::Undo) undo = action;
  require(undo && undo->isEnabled(), "Window Undo action available with code focus");
  undo->trigger();
  require(stack->index() == 1 && contour() == first, "Menu Undo reverts the previous Execute");
  undo->trigger();
  require(stack->index() == 0 && contour() == original && !undo->isEnabled(),
          "Menu Undo stops at the original contour");
}

static void integration(const QString& screenshot) {
  QTemporaryDir temporary;
  const QDir dir(temporary.path());
  write(dir.filePath("test.mp"),"lineheight:=88;penwidth:=88;nuqta:=123.2;showAnchors:=1;\n");
  write(dir.filePath("glyphs.mp"),R"(defchar(editor.test,123,300,-1,-1);
%%beginparams
z.p = (40,130);
%%beginverbatim
pair offsetPair;
offsetPair := (10,0);
%%endverbatim
%%beginpaths
fill liii0((0,0),offsetPair,(0,0))--(180,0)--liii0((180,100),offsetPair,(0,0))--(0,100)--cycle;
%%endpaths
%%beginbody
pair indirect;
indirect := z.p;
setMarkAnchor(top,z.p);
setMarkAnchor(shared,indirect);
enddefchar;
)");
  Font font;
  require(font.loadFile(dir.filePath("test.mp")),"Load integration font");
  QApplication::restoreOverrideCursor();
  auto* glyph = font.glyphs.first();
  std::unique_ptr<GlyphWindow> window(new GlyphWindow(glyph));
  window->resize(1450,950); window->show(); QApplication::processEvents();
  auto* editor = window->findChild<MetaPostEditor*>();
  auto* execute = window->findChild<QPushButton*>("executeCode");
  auto* code = editor->textEdit();
  const auto original = glyph->source();
  window->activateWindow(); code->setFocus(); QApplication::processEvents();
  auto* view = window->findChild<GlyphView*>();
  auto* firstKnot = itemWithKey(view->getScene(), SourceLinks::pointKey(0,0));
  auto* otherKnot = itemWithKey(view->getScene(), SourceLinks::pointKey(0,2));
  require(firstKnot && otherKnot, "Both interpolated knots have source identities");
  view->setFocus();
  QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, view->mapFromScene(firstKnot->scenePos()));
  require(firstKnot->isSelected() && view->scene()->selectedItems().size() == 1, "Click selects one interpolated knot");
  require(firstKnot->data(SourceLinks::HighlightRole).toBool() && !otherKnot->data(SourceLinks::HighlightRole).toBool(),
      "Clicking a knot must not highlight another use of its interpolation macro or parameter");
  const auto firstSource = linkedSource(code);
  require(firstSource.size() == 1, "One selected knot has one source expression");
  QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::ControlModifier, view->mapFromScene(otherKnot->scenePos()));
  require(firstKnot->isSelected() && otherKnot->isSelected() && view->scene()->selectedItems().size() == 2,
      "Modifier-click adds the second knot to the selection");
  const auto bothSources = linkedSource(code);
  require(bothSources.size() == 2 && bothSources.contains(firstSource.first()) && bothSources.join('\n').contains("(180,100)"),
      "Each selected knot highlights its own source expression");
  QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::ControlModifier, view->mapFromScene(otherKnot->scenePos()));
  require(!otherKnot->data(SourceLinks::HighlightRole).toBool() && linkedSource(code) == firstSource,
      "Toggling off a knot removes its canvas and source highlights");
  view->scene()->clearSelection();
  require(linkedSource(code).isEmpty(), "Clearing the selection clears the source highlights");
  code->setFocus();
  code->setTextCursor(code->document()->find("(180,100)"));
  require(otherKnot->data(SourceLinks::HighlightRole).toBool() && !firstKnot->data(SourceLinks::HighlightRole).toBool(),
      "Selecting an interpolation expression highlights its own knot");
  code->setTextCursor(code->document()->find("offsetPair :="));
  require(firstKnot->data(SourceLinks::HighlightRole).toBool() && otherKnot->data(SourceLinks::HighlightRole).toBool(),
      "Selecting the shared parameter declaration highlights both uses");
  auto* parameter=itemWithKey(view->getScene(),SourceLinks::parameterKey("z.p"));
  require(parameter,"Parameter has a stable source identity");
  auto declaration=code->document()->find("z.p =");
  code->setTextCursor(declaration);
  require(parameter->data(SourceLinks::HighlightRole).toBool(), "Selecting a parameter declaration highlights its point");
  auto* shared=itemWithKey(view->getScene(),SourceLinks::anchorKey("shared",1),"anchorMarker");
  require(shared && shared->data(SourceLinks::HighlightRole).toBool(), "Shared and indirect anchors highlight from their common parameter");
  require(view->scene()->selectedItems().isEmpty(), "Source navigation does not change drag selection");
  const int cursorPosition=code->textCursor().position(), cursorAnchor=code->textCursor().anchor();
  view->setFocus(); view->scene()->clearSelection(); parameter->setSelected(true);
  require(linkedSource(code).join('\n').contains("z.p ="), "Selecting graphical parameter highlights its assignment");
  require(code->textCursor().position()==cursorPosition && code->textCursor().anchor()==cursorAnchor,
      "Graphical selection preserves text cursor and selection");
  auto* literal=itemWithKey(view->getScene(),SourceLinks::pointKey(0,1));
  require(literal,"Outline knot has a stable path/point identity");
  view->scene()->clearSelection(); literal->setSelected(true);
  require(linkedSource(code).contains("(180,0)"), "Selecting an outline point highlights its path expression");
  code->setFocus(); auto pointCode=code->document()->find("(180,0)"); code->setTextCursor(pointCode);
  require(literal->data(SourceLinks::HighlightRole).toBool(), "Selecting a path expression highlights its outline point");
  auto* anchorLabel=itemWithKey(view->getScene(),SourceLinks::anchorKey("top",1),"anchorLabel");
  require(anchorLabel && anchorLabel->isVisible(),"Computed anchor label is visible");
  view->scene()->clearSelection(); view->setFocus();
  QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,
      anchorLabel->deviceTransform(view->viewportTransform()).map(anchorLabel->boundingRect().center()).toPoint());
  require(linkedSource(code).join('\n').contains("setMarkAnchor(top,z.p)"), "Clicking computed anchor label highlights its declaration");
  const auto labelPosition=anchorLabel->deviceTransform(view->viewportTransform()).map(anchorLabel->boundingRect().center()).toPoint();
  QTest::mousePress(view->viewport(),Qt::LeftButton,Qt::NoModifier,labelPosition);
  QGraphicsSceneMouseEvent labelMove(QEvent::GraphicsSceneMouseMove);
  labelMove.setScenePos(view->mapToScene(labelPosition+QPoint(8,8)));
  labelMove.setLastScenePos(view->mapToScene(labelPosition)); labelMove.setButtons(Qt::LeftButton);
  QApplication::sendEvent(view->scene(),&labelMove);
  QTest::mouseRelease(view->viewport(),Qt::LeftButton,Qt::NoModifier,labelPosition+QPoint(8,8));
  require(!window->isWindowModified() && glyph->source()==original && !code->document()->isUndoAvailable(),
      "Bidirectional navigation changes neither source, undo nor dirty state");
  require(glyph->undoStack()->count()==0,"Computed anchor label drag creates no geometry undo entry");
  if (!screenshot.isEmpty()) require(window->grab().save(screenshot+".links.png"),"Save linked-selection preview");
  code->setFocus();
  QTest::keySequence(code, QKeySequence::Find);
  require(editor->findChild<QLineEdit*>("findText")->hasFocus(), "Find shortcut opens the editor search bar");
  QTest::keyClick(editor->findChild<QLineEdit*>("findText"), Qt::Key_Escape);
  require(code->hasFocus(), "Escape closes search and returns focus to code");
  replace(code,"setMarkAnchor(top,z.p);","setMarkAnchor(top,z.p);\n% unfinished code stays here");
  require(window->isWindowModified(), "Unexecuted text changes participate in close protection");
  QTest::keySequence(code,QKeySequence::Undo);
  require(editor->toPlainText() == original, "Undo shortcut edits code when source editor has focus");
  QTest::keySequence(code,QKeySequence::Redo);
  require(editor->toPlainText().contains("unfinished"), "Redo shortcut restores unexecuted code");
  // Exercise the real graphical point movement, not just the source synchronization API.
  PairItem* editable = nullptr;
  for (auto* item : view->scene()->items()) if (auto* pair = dynamic_cast<PairItem*>(item))
    if (pair->toolTip().contains("z.p")) editable = pair;
  require(editable,"Graphical anchor parameter is editable");
  const auto start = editable->mapToScene(QPointF());
  const auto end = editable->mapToScene(QPointF(20,20));
  QGraphicsSceneMouseEvent press(QEvent::GraphicsSceneMousePress);
  press.setScenePos(start); press.setButton(Qt::LeftButton); press.setButtons(Qt::LeftButton);
  QApplication::sendEvent(view->scene(),&press);
  QGraphicsSceneMouseEvent move(QEvent::GraphicsSceneMouseMove);
  move.setScenePos(end); move.setLastScenePos(start); move.setButtons(Qt::LeftButton);
  QApplication::sendEvent(view->scene(),&move);
  QGraphicsSceneMouseEvent release(QEvent::GraphicsSceneMouseRelease);
  release.setScenePos(end); release.setLastScenePos(end); release.setButton(Qt::LeftButton);
  QApplication::sendEvent(view->scene(),&release);
  require(editor->toPlainText().contains("unfinished code stays here") && editor->toPlainText().contains("(60,150)"),
      "Actual graphical property changes merge into pending source");
  require(!editor->hasConflict() && execute->isEnabled(), "Disjoint edits allow execution");
  for (auto* action : window->findChildren<QAction*>()) if (action->shortcut() == QKeySequence::Save) action->trigger();
  require(editor->toPlainText().contains("unfinished") && window->statusBar()->currentMessage().contains("unexecuted"),
      "Save cannot silently omit pending source changes");
  view->setFocus(); QApplication::processEvents();
  QTest::keySequence(view,QKeySequence::Undo);
  require(editor->toPlainText().contains("(40,130)") && editor->toPlainText().contains("unfinished"), "Actual graphical undo keeps draft");
  QTest::keySequence(view,QKeySequence::Redo);
  editor->textEdit()->setFocus(); QApplication::processEvents();
  require(window->findChildren<QAction*>().size() > 0, "Actions available");
  QTest::keySequence(code,QKeySequence::Replace);
  require(editor->findChild<QLineEdit*>("replacementText")->isVisible(), "Replace shortcut expands replacement controls");
  editor->findChild<QLineEdit*>("findText")->setText("setMarkAnchor");
  editor->findChild<QLineEdit*>("replacementText")->setText("setMarkAnchor");
  QApplication::processEvents();
  if (!screenshot.isEmpty()) require(window->grab().save(screenshot),"Save editor screenshot");
  window->executeCommands();
  require(!editor->hasConflict() && !editor->hasPendingChanges(), "Executing own draft accepts normalized source without conflict");
  require(glyph->source().contains("unfinished code stays here"), "Executed body comments retained");
  require(code->document()->isUndoAvailable(), "Execution preserves text history");
  const auto current = glyph->source();
  replace(code,"(60,150)","(70,160)");
  glyph->setPropertyWithUndo("z.p",QPointF(80,170));
  const auto conflicted = editor->toPlainText();
  require(editor->hasConflict() && !execute->isEnabled(), "Actual same-parameter conflict blocks Execute");
  const int index = glyph->undoStack()->index();
  window->executeCommands();
  require(glyph->undoStack()->index() == index && editor->toPlainText() == conflicted,
      "Programmatic Execute cannot overwrite conflicting drawing or code");
  editor->keepDraft();
  require(execute->isEnabled(), "Explicit conflict choice enables Execute");
  window->executeCommands();
  require(glyph->source().contains("(70,160)") && !editor->hasPendingChanges(), "Explicitly chosen draft executes");
  glyph->undoStack()->undo();
  require(editor->toPlainText().contains("(80,170)") && !editor->hasConflict(), "Drawing undo after execution synchronizes");
  require(original != current, "Fixture genuinely changed model");
}
static void realFontLinks(const QString& project,const QString& screenshot) {
  Font font;
  require(font.loadFile(project),"Load real font for read-only source navigation");
  QApplication::restoreOverrideCursor();
  // The final form reuses the isolated form's drawing macro.
  for (const auto& name:QStringList{"noon.isol.expa","noon.fina.expa.afterbeh"}) {
    auto* glyph=font.glyphperName.value(name);
    require(glyph,"Real noon glyph exists");
    const auto before=glyph->source();
    std::unique_ptr<GlyphWindow> window(new GlyphWindow(glyph));
    window->resize(1500,950); window->show(); window->activateWindow(); QApplication::processEvents();
    auto* editor=window->findChild<MetaPostEditor*>(); auto* code=editor->textEdit();
    auto* view=window->findChild<GlyphView*>();
    code->setFocus();
    auto declaration=code->document()->find(name=="noon.isol.expa" ? "z.marktop.offset.noon.isol.expa =" : "z.marktop.offset.noon.fina.expa.afterbeh =");
    require(!declaration.isNull(),"Real upper-mark offset declaration exists");
    code->setTextCursor(declaration);
    auto* anchor=itemWithKey(view->getScene(),SourceLinks::anchorKey("marks_topmarks",1),"anchorMarker");
    require(anchor && anchor->data(SourceLinks::HighlightRole).toBool(),"Real computed anchor follows its placement expression and authored offset");
    if (name=="noon.isol.expa") {
      auto* point=itemWithKey(view->getScene(),SourceLinks::pointKey(0,0));
      require(point,"Real parameterized outline point has a source identity");
      view->setFocus(); view->scene()->clearSelection(); point->setSelected(true);
      require(!linkedSource(code).isEmpty(),"Real parameterized outline expression maps to its declaration");
    }
    require(glyph->source()==before && !editor->hasPendingChanges() && !window->isWindowModified() && glyph->undoStack()->count()==0,
        "Real-font inspection preserves source and undo state");
    if (!screenshot.isEmpty()) require(window->grab().save(screenshot+"."+name+".png"),"Save real-font navigation preview");
  }
}
int main(int argc, char** argv) {
  QApplication application(argc,argv);
  try {
    if (argc == 3 && QByteArray(argv[1]) == "--open-properties") {
      openMadinaProperties(QString::fromLocal8Bit(argv[2]));
      return 0;
    }
    standalone();
    sourceIndex();
    previewDependencies();
    editAndProof();
    executeHistory();
    integration(argc>1 ? QString::fromLocal8Bit(argv[1]) : QString());
    if (argc>2) realFontLinks(QString::fromLocal8Bit(argv[2]),QString::fromLocal8Bit(argv[1]));
    std::cout << "MetaPost editor checks passed\n";
    return 0;
  } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
