#include "OtLayout.h"
#include "LookupPatterns.h"
#include "glyphwindow.h"
#include "font.hpp"
#include <QtTest>
#include <stdexcept>

namespace {
void require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}
QByteArray parameterBytes(const QDir& dir) {
  QFile input(dir.filePath("parameters.json"));
  require(input.open(QIODevice::ReadOnly), "Open saved parameters");
  return input.readAll();
}
QJsonObject parameters(const QDir& dir) {
  return QJsonDocument::fromJson(parameterBytes(dir)).object();
}
}

void testPositioningAnchors(const QString& directory, const QString& plugin, const QString& proof) {
  QTemporaryDir temporary;
  require(temporary.isValid(), "Create isolated project");
  QDir dir(temporary.path());
  QDir source(directory);
  for (const auto& name : source.entryList({"*.mp","*.fea","font-project.json","parameters.json"}, QDir::Files))
    require(QFile::copy(source.filePath(name), dir.filePath(name)), "Copy Madina fixture");
  require(QFile::copy(plugin, dir.filePath(QFileInfo(plugin).fileName())), "Copy Madina plugin");
  require(dir.mkdir("images") && QFile::copy(source.filePath("images/meem.init.jpg"), dir.filePath("images/meem.init.jpg")),
          "Copy the tracing reference");
  QFile fixture(dir.filePath("parameters.json"));
  {
    // An ordinary positioning window Save must not sort the real font either.
    const auto reference = parameterBytes(dir);
    Font font;
    require(font.loadFile(dir.filePath("madina.mp")), "Open Madina for a layout save");
    QApplication::restoreOverrideCursor();
    auto drawing = font.positioningFont();
    OtLayout layout(drawing.get(), true, true);
    layout.loadLookupFile("features.fea");
    PositioningAnchors::saveLayout(fixture.fileName(), layout);
    require(parameterBytes(dir)==reference, "Save the original Madina parameters byte for byte");
    auto* model = PositioningAnchors::forFont(&font);
    auto* meem = font.glyphperName.value("meem.init");
    const auto rows = model->anchors(meem, "defaultmarkposition");
    auto top = std::find_if(rows.begin(), rows.end(), [](const auto& a) { return a.name == "topmarks"; });
    require(top != rows.end(), "Locate the real Madina upper anchor");
    model->adjust(meem, top->key, {1, 0});
    require(parameterBytes(dir)!=reference, "Edit the real project copy");
    meem->undoStack()->undo();
    require(parameterBytes(dir)==reference, "Undo restores the original Madina parameters byte for byte");

    // The dot and its lower vowel share a lookup but have independent offsets.
    auto* beh = font.glyphperName.value("behshape.init");
    auto stackAnchor = [&](const QString& mark) {
      for (const auto& a : model->anchors(beh, "rehwaw.stack.isolated"))
        if (a.name.section(" · ", 0, 0) == mark) return a;
      throw std::runtime_error("Missing contextual dot or vowel anchor");
    };
    const auto dot = stackAnchor("onedotdown");
    const auto kasra = stackAnchor("kasra");
    model->adjust(beh, dot.key, {1, 0});
    require(stackAnchor("onedotdown").resolved == dot.resolved + QPoint(1, 0)
                && stackAnchor("kasra").resolved == kasra.resolved,
            "Editing a contextual dot leaves its kasra in place");
    beh->undoStack()->undo();
    require(parameterBytes(dir)==reference, "Undo preserves the other classes in the shared lookup");
  }
  // Deliberately unsorted lookup and glyph names. Use the native four-space
  // formatting and CRLF so a whole-document sort or newline conversion fails.
  const auto originalBytes = QByteArray(R"({
    "unrelated": {
        "preserve": true
    },
    "defaultmarkposition": {
        "topmarks": {
            "topmarks": {
                "baseparameters": {
                    "meem.init": [
                        26,
                        -83
                    ],
                    "behshape.fina.expa": [
                        129,
                        -151
                    ]
                }
            }
        }
    }
}
)").replace("\n", "\r\n");
  auto editedBytes = originalBytes;
  editedBytes.replace("26,", "56,").replace("-83", "-63");
  const auto original = QJsonDocument::fromJson(originalBytes).object();
  const auto expected = QJsonDocument::fromJson(editedBytes).object();
  require(fixture.open(QIODevice::WriteOnly), "Seed test parameters");
  fixture.write(originalBytes);
  fixture.close();
  for (bool reopen : {false, true}) {
    Font font;
    require(font.loadFile(dir.filePath("madina.mp")), "Load copied Madina font");
    QApplication::restoreOverrideCursor();
    auto* glyph = font.glyphperName.value("meem.init");
    require(glyph && glyph->getEdge(), "Draw initial meem");
    const auto sourceText = glyph->source();
    GlyphWindow window(glyph);
    window.resize(1450, 970);
    window.show();
    QApplication::processEvents();
    auto* view = window.findChild<GlyphView*>();
    auto* scene = view->getScene();
    auto* show = window.findChild<QCheckBox*>("calculatedAnchors");
    auto* selector = window.findChild<QComboBox*>("anchorLookup");
    auto* model = PositioningAnchors::forFont(&font);
    show->click();
    QApplication::processEvents();
    if (!show->isChecked()) qWarning() << window.statusBar()->currentMessage();
    require(selector->currentText()=="defaultmarkposition" && selector->count()>1, "Discover default and contextual mark lookups");
    auto top = [&] {
      for (const auto& info : scene->anchorInfos())
        if (info.name=="topmarks" && info.type==7) return info;
      throw std::runtime_error("Missing topmarks in the glyph editor");
    };
    auto width = [&](double value) {
      glyph->setProperty("lefttatweel", QVariant::fromValue(Glyph::AxisType{value}));
      QApplication::processEvents();
    };
    // Madina 77d0b3f narrowed meem.init to 327 units. Its upper anchor is
    // at int(0.4 * 327), then follows the translation of the left join.
    const QPoint neutral(130, 500);
    const QPoint savedOffset(26, -83);
    const auto savedTop = [&](int translation) {
      return neutral + QPoint(translation, 0) + savedOffset;
    };
    const auto dragStart = savedTop(-31);
    const auto stretched = savedTop(2464);
    auto verify = [&](QPoint delta) {
      for (auto [axis,translation] : {std::pair{0.,0}, {-.5,-62}, {-.25,-31}, {10.,1232}, {20.,2464}}) {
        width(axis);
        require(top().point == savedTop(translation)+delta, "Resolved anchor follows the active width and saved delta");
      }
    };
    const QPoint movement(30,20);
    if (reopen) {
      verify(movement);
      return;
    }
    using namespace digitalkhatt::layout;
    auto drawing = font.positioningFont();
    OtLayout live(drawing.get(), true, true);
    live.loadLookupFile("features.fea");
    QObject liveOwner;
    model->watchLayout(&liveOwner, &live);
    const auto keyBefore = top().key;
    const auto patterns = lookupPatterns(live, "defaultmarkposition");
    auto match = std::find_if(patterns.begin(), patterns.end(), [](const auto& p) {
      return p.subtable == "topmarks" && p.markClass == "topmarks";
    });
    require(match != patterns.end(), "Locate topmarks");
    AnchorTarget target{match->lookup, match->markClass, "meem.init", match->subtableIndex, AnchorRole::Base};
    setAnchorAdjustment(live, target, Point{13, -45});
    QSignalSpy errors(model, &PositioningAnchors::error);
    model->adjust(glyph, keyBefore, movement);
    require(errors.count()==1 && parameters(dir)==original && anchorAdjustment(live,target)==Point{13,-45},
            "Protect unsaved changes to the same anchor");
    setAnchorAdjustment(live, target, Point{26,-83});
    verify({});
    width(-.25);
    const auto key = top().key;
    scene->focusAnchor(key);
    view->resetTransform();
    view->centerOn(155,-185);
    QApplication::processEvents();
    const auto start = view->mapFromScene(QPointF(dragStart.x(), -dragStart.y()));
    auto* viewport = view->viewport();
    require(viewport->rect().contains(start), "Anchor visible for drag");
    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, start);
    require(scene->mouseGrabberItem() && scene->mouseGrabberItem()->data(1)==key, "Press grabs the calculated anchor");
    const auto end = start + QPoint(movement.x(),-movement.y());
    QMouseEvent move(QEvent::MouseMove, end, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &move);
    require(top().point==dragStart+movement && parameters(dir)==original, "Preview only until release");
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, end);
    QApplication::processEvents();
    require(parameterBytes(dir)==editedBytes, "Drag changes only the two coordinates in their original position");
    require(anchorAdjustment(live,target)==Point{56,-63}, "Live positioning window receives the saved adjustment");
    require(glyph->source()==sourceText && !font.glyphHasSourceChanges(glyph), "Dragging leaves the drawing unchanged");
    if (!proof.isEmpty()) window.grab().save(proof);
    glyph->undoStack()->undo();
    require(parameterBytes(dir)==originalBytes, "Undo restores the file byte for byte");
    glyph->undoStack()->redo();
    require(parameterBytes(dir)==editedBytes, "Redo preserves nested key order");
    verify(movement);
    scene->focusAnchor(key);
    window.findChild<QPushButton*>("resetAnchorOffset")->click();
    require(top().point==stretched-savedOffset, "Reset returns to the width-specific calculated point");
    glyph->undoStack()->undo();
    require(parameterBytes(dir)==editedBytes, "Undo reset restores the original key position");

    auto* bowl = font.glyphperName.value("behshape.fina.expa");
    auto bowlTop = [&] {
      for (const auto& a : model->anchors(bowl, "defaultmarkposition"))
        if (a.name=="topmarks") return a;
      throw std::runtime_error("Missing bowl anchor");
    };
    bowl->setProperty("righttatweel", QVariant::fromValue(Glyph::AxisType{-.5}));
    require(bowlTop().resolved==QPoint(527,349), "Right-side shrinking follows bowl");
    bowl->setProperty("lefttatweel", QVariant::fromValue(Glyph::AxisType{10.}));
    bowl->setProperty("righttatweel", QVariant::fromValue(Glyph::AxisType{20.}));
    require(bowlTop().resolved==QPoint(2406,349), "Combined left and right stretching follows bowl");

    auto* fatha = font.glyphperName.value("fatha");
    auto mark = [&] {
      for (const auto& a : model->anchors(fatha, "defaultmkmk"))
        if (a.name.startsWith("topmarks")) return a;
      throw std::runtime_error("Missing mark-to-mark anchor");
    };
    fatha->setProperty("lefttatweel", QVariant::fromValue(Glyph::AxisType{5.}));
    require(mark().resolved==QPoint(424,-86), "Stretched fatha follows sloping mark origin");
    model->adjust(fatha, mark().key, {10,12});
    require(parameterBytes(dir).indexOf("\"defaultmkmk\"") > parameterBytes(dir).indexOf("\"defaultmarkposition\""),
            "Append a new lookup after the existing ones");
    require(parameters(dir)["defaultmkmk"].toObject()["defaultmkmktop"].toObject()["topmarks"]
        .toObject()["markparameters"].toObject()["fatha"]==QJsonArray{10,12}, "Save mark-side adjustments");
    fatha->setProperty("lefttatweel", QVariant::fromValue(Glyph::AxisType{-1.5}));
    require(mark().resolved==QPoint(33,39), "Shrinking retains the new mark adjustment");
    fatha->undoStack()->undo();
    require(parameterBytes(dir)==editedBytes, "Remove an empty mark adjustment branch on undo");
    const auto previous = glyph->source();
    auto revised = previous;
    revised.replace("%%beginbody", "%%beginbody\nsetAnchor(marktop,(260,640));");
    glyph->setPropertyWithUndo("source", revised);
    const auto modified = top().point;
    require(modified.y()>550, "Refresh modified landmarks while stretched");
    glyph->undoStack()->undo();
    require(top().point==stretched+movement, "Undo source edit restores anchor on the active alternate");

    // A direct file edit must not be replaced by a stale preview or stale undo.
    require(fixture.open(QIODevice::WriteOnly), "Simulate an external edit");
    fixture.write(QJsonDocument(original).toJson());
    fixture.close();
    errors.clear();
    model->adjust(glyph, key, movement);
    require(errors.count()==1 && parameters(dir)==original, "Protect concurrent file changes");
    auto* reload = window.findChild<QToolButton*>("reloadPositioning");
    reload->click();
    require(top().point==stretched && selector->currentText()=="defaultmarkposition",
            "Reload preserves the chosen lookup and updates the active width");
    require(fixture.open(QIODevice::WriteOnly), "Restore adjusted test file");
    fixture.write(QJsonDocument(expected).toJson());
    fixture.close();
    reload->click();
    require(top().point==stretched+movement, "Reload the saved offset before reopening");
    selector->setCurrentText("rehwaw.vowel.isolated");
    require(selector->currentText()=="rehwaw.vowel.isolated",
            "The contextual kasra adjustment is available separately");
    const auto contextual = scene->anchorInfos();
    require(std::any_of(contextual.cbegin(), contextual.cend(), [](const auto& a) {
      return a.type==7 && a.name.startsWith("kasra");
    }), "Changing lookup refreshes the displayed class");
    show->click();
    for (const auto& info : scene->anchorInfos())
      require(info.type!=7, "Disable the positioning overlay independently of drawing anchors");
  }
}
