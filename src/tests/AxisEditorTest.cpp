#include "axiseditor.hpp"
#include "glyph.hpp"
#include "glyphparametercontroller.hpp"
#include <QApplication>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QSlider>
#include <QStyleOptionSlider>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <algorithm>
#include <iostream>
#include <stdexcept>

static void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

template<typename T>
static T* child(QWidget* parent, const QString& name) {
  auto* widget = parent->findChild<T*>(name);
  if (!widget) throw std::runtime_error(("Missing widget " + name).toStdString());
  return widget;
}

static QRect handleRect(QSlider* slider) {
  QStyleOptionSlider option;
  option.initFrom(slider);
  option.orientation = Qt::Horizontal;
  option.minimum = slider->minimum();
  option.maximum = slider->maximum();
  option.sliderPosition = slider->sliderPosition();
  option.sliderValue = slider->value();
  option.singleStep = slider->singleStep();
  option.pageStep = slider->pageStep();
  option.subControls = QStyle::SC_SliderGroove | QStyle::SC_SliderHandle;
  return slider->style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, slider);
}

static void fastDrag(QSlider* slider, Glyph* glyph, QDoubleSpinBox* value) {
  const QPoint press = handleRect(slider).center();
  QMouseEvent down(QEvent::MouseButtonPress, press, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(slider, &down);
  require(slider->isSliderDown(), "mouse grabs the visible handle");
  for (int i = 0; i < 100; ++i) {
    const QPoint target(i % 2 ? slider->width() - 1 : 0, press.y());
    QMouseEvent move(QEvent::MouseMove, target, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(slider, &move);
    require(slider->value() == slider->sliderPosition() &&
        glyph->axis("weight") == (i % 2 ? value->maximum() : value->minimum()) && value->value() == glyph->axis("weight"),
        "fast drag keeps handle, fill, model and number synchronized");
    const auto bounds = handleRect(slider);
    require(i % 2 ? bounds.right() >= slider->width() - 2 : bounds.left() <= 1,
        "handle geometry reaches both drag endpoints");
    slider->grab(); // Exercise painting between successive drag events too.
  }
  QMouseEvent up(QEvent::MouseButtonRelease, QPoint(slider->width() - 1, press.y()),
                 Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(slider, &up);
  require(!slider->isSliderDown() && glyph->axis("weight") == 900, "release preserves the final drag value");
}

static void fineDrag(QSlider* slider, Glyph* glyph) {
  const int before = glyph->undoStack()->index();
  const auto start = handleRect(slider).center();
  QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, start);
  QPoint position = start;
  while (position.x() < slider->width() - 1 && glyph->axis("lefttatweel") == 0) {
    position.rx()++;
    QMouseEvent move(QEvent::MouseMove, position, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(slider, &move);
  }
  QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, position);
  const auto value = glyph->axis("lefttatweel");
  require(value > 0 && value < 0.1 && glyph->undoStack()->index() == before + 1, "drag reaches a value between tenths");
  glyph->undoStack()->undo();
  require(glyph->axis("lefttatweel") == 0 && slider->value() == 0, "undo restores the start of a fine drag");
}

static void writeFile(const QString& path, const QByteArray& data) {
  QFile file(path);
  require(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "write test font");
}

static void checkForm() {
  QTemporaryDir dir;
  writeFile(dir.filePath("test.mp"), "lineheight:=88;penwidth:=88;nuqta:=123.2;\n");
  writeFile(dir.filePath("font-project.json"), R"({
    "schemaVersion":2, "groups":[], "glyphGroups":{}, "internalParameters":[
      {"key":"weight","label":"Weight","metaPostIndex":101,"min":100,"default":400,"max":900,"step":2.5},
      {"key":"scale","label":"Scale","metaPostIndex":100,"min":50,"default":100,"max":200},
      {"key":"hidden","label":"Hidden","metaPostIndex":102,"min":0,"default":0,"max":5,"visible":false}
    ]})");
  writeFile(dir.filePath("glyphs.mp"), R"(defchar(test.axes,123,300,-1,-1);
%%beginparams
z.sample = (1.125,2.375);
%%beginverbatim
glyphParamRange[0] := (-1.5,3);
%%endverbatim
%%beginpaths
fill (0,0)--(20,0)--(20,30)--cycle;
%%endpaths
enddefchar;
defchar(test.other,124,10,-1,-1);
%%beginbody
fill unitsquare;
enddefchar;
)");
  Font font;
  require(font.loadFile(dir.filePath("test.mp")), "load axis test font");
  QApplication::restoreOverrideCursor();
  auto* glyph = font.glyphs.first();
  GlyphParameterController dock(glyph), second(glyph);
  dock.resize(720, 800);
  dock.show();
  QApplication::processEvents();
  auto* editor = child<AxisEditor>(&dock, "weight");
  auto* slider = child<QSlider>(editor, "axisSlider");
  auto* number = child<QDoubleSpinBox>(editor, "axisValue");
  auto* reset = child<QToolButton>(editor, "axisReset");
  auto* mirror = child<QDoubleSpinBox>(child<AxisEditor>(&second, "weight"), "axisValue");
  auto* resetAll = child<QPushButton>(&dock, "resetDesignAxes");
  auto* stack = glyph->undoStack();
  auto* disclosure = child<QToolButton>(&dock, "toggleGlyphDetails");
  auto* details = child<QLabel>(&dock, "sourceFile")->parentWidget();
  for (const auto* name : {"sourceFile", "name", "unicode", "width", "height", "depth", "image", "components"})
    require(child<QWidget>(&dock, name)->parentWidget() == details, "all built-in properties share the details section");
  require(!disclosure->isChecked() && !details->isVisible() && editor->isVisible(),
          "glyph details start collapsed with the slider visible");
  require(resetAll->mapTo(&dock, {}).y() < child<QWidget>(&dock, "z.sample")->mapTo(&dock, {}).y(),
          "the sliders and their reset precede authored MetaPost fields");
  QTest::mouseClick(disclosure, Qt::LeftButton);
  require(details->isVisible() && disclosure->arrowType() == Qt::DownArrow, "opening details reveals the fields");
  QTest::keyClick(disclosure, Qt::Key_Space);
  require(!details->isVisible() && disclosure->arrowType() == Qt::RightArrow, "details can be closed with the keyboard");
  require(stack->count() == 0 && number->value() == 400 && !reset->isEnabled(), "opening reads the glyph without edits");
  require(number->minimum() == 100 && number->maximum() == 900 && number->singleStep() == 2.5 &&
          slider->singleStep() == 1 && slider->pageStep() == 2500, "fine slider steps coexist with the project's numeric and page steps");
  require(child<QLabel>(&dock, "sourceFile")->text().endsWith("glyphs.mp") && !dock.findChild<AxisEditor*>("hidden"),
          "source file is read-only and hidden parameters have no editor");
#ifdef Q_OS_MAC
  require(slider->style()->objectName() == "fusion", "axis sliders keep handle and track painting synchronous");
#endif
  slider->setValue(65000);
  require(glyph->axis("weight") == 650 && mirror->value() == 650 && reset->isEnabled(), "slider updates both editors");
  fastDrag(slider, glyph, number);
  require(stack->count() == 2, "one fast drag is one undo step");
  stack->undo();
  require(number->value() == 650 && mirror->value() == 650 && stack->canRedo(), "undo drag restores both editors");
  stack->redo();
  require(number->value() == 900 && slider->value() == slider->maximum(), "redo drag restores its endpoint");
  slider->setSliderDown(true);
  slider->setValue(80000);
  slider->setValue(70000);
  slider->setSliderDown(false);
  stack->undo();
  require(stack->count() == 3 && number->value() == 900, "consecutive drags on the same slider undo separately");

  number->selectAll();
  QTest::keyClicks(number, "675.25");
  QTest::keyClick(number, Qt::Key_Return);
  require(glyph->axis("weight") == 675.25 && slider->value() == 67525, "the slider represents typed hundredths exactly");
  QTest::mouseClick(reset, Qt::LeftButton);
  require(glyph->axis("weight") == 400 && !reset->isEnabled() && stack->count() == 4, "reset has its own undo step");
  stack->undo();
  require(mirror->value() == 675.25 && slider->value() == 67525 && reset->isEnabled(), "undo reset restores the exact typed value");
  stack->redo();
  require(mirror->value() == 400 && !reset->isEnabled(), "redo reset restores the nonzero default");

  auto* left = child<QSlider>(child<AxisEditor>(&dock, "lefttatweel"), "axisSlider");
  auto* right = child<QSlider>(child<AxisEditor>(&dock, "righttatweel"), "axisSlider");
  require(left->minimum() == -150 && left->maximum() == 300 && right->minimum() == 0 && right->maximum() == 0,
          "the shipped range and its locked opposite side reach the form");
  fineDrag(left, glyph);
  QTest::keyClick(left, Qt::Key_Left);
  require(glyph->axis("lefttatweel") == -0.01, "an arrow key steps by a hundredth on a legacy extension axis");
  child<QSlider>(child<AxisEditor>(&dock, "scale"), "axisSlider")->setValue(15000);
  glyph->setProperty("hidden", QVariant::fromValue(Glyph::AxisType{2}));
  const int beforeReset = stack->count();
  resetAll->click();
  require(glyph->axis("lefttatweel") == 0 && glyph->axis("scale") == 100 && glyph->axis("hidden") == 0 &&
          stack->count() == beforeReset + 1, "reset all restores all project defaults together");
  resetAll->click();
  require(stack->count() == beforeReset + 1, "resetting default values adds no undo entry");
  stack->undo();
  require(glyph->axis("lefttatweel") == -0.01 && glyph->axis("scale") == 150 && glyph->axis("hidden") == 2,
          "undo restores all reset axes at full slider precision");
  stack->redo();

  auto* point = child<QWidget>(&dock, "z.sample");
  auto* x = qobject_cast<QDoubleSpinBox*>(point->focusProxy());
  require(x, "point row has an editable X coordinate");
  x->setValue(3.25);
  require(glyph->property("z.sample").toPointF() == QPointF(3.25, 2.375), "editing X preserves the full precision of Y");
  stack->undo();
  require(glyph->property("z.sample").toPointF() == QPointF(1.125, 2.375), "undo restores the MetaPost pair");
  QPointer<AxisEditor> previous = editor;
  disclosure->click();
  QString revised = glyph->source();
  revised.replace("z.sample", "z.changed");
  revised.replace("(-1.5,3)", "(-2,2);\nglyphParamRange[101] := (-200,200)");
  glyph->setPropertyWithUndo("source", revised);
  auto* updated = child<QDoubleSpinBox>(child<AxisEditor>(&dock, "weight"), "axisValue");
  require(!previous && details->isVisible() && !child<QToolButton>(&second, "toggleGlyphDetails")->isChecked() &&
          !dock.findChild<QWidget*>("z.sample") && dock.findChild<QWidget*>("z.changed") &&
          updated->minimum() == 200 && updated->maximum() == 600, "source reload replaces old editors and recomputes glyph limits");
  stack->undo();
  require(dock.findChild<QWidget*>("z.sample") && !dock.findChild<QWidget*>("z.changed") && stack->canRedo(),
          "undo source reload restores the form without writing an edit");
  dock.setGlyph(font.glyphs.last());
  auto* width = child<QDoubleSpinBox>(&dock, "width");
  width->setValue(25);
  require(glyph->width() == 300 && font.glyphs.last()->width() == 25, "switching glyphs directs edits to the new glyph");
  font.glyphs.last()->undoStack()->undo();
  require(width->value() == 10, "undo also refreshes ordinary numeric properties");
  dock.setGlyph(nullptr);
  for (auto* form : dock.findChildren<QFormLayout*>()) require(form->rowCount() == 0, "detaching clears every row");
  require(!resetAll->isEnabled(), "detaching disables reset");
}

static void checkMadina(const QString& path) {
  Font font;
  require(font.loadFile(path), "load Madina");
  QApplication::restoreOverrideCursor();
  const auto& parameters = font.project.internalParameters();
  const auto parameter = std::find_if(parameters.begin(), parameters.end(),
      [](const ProjectParameter& p) { return p.key == "lefttatweel"; });
  require(parameter != parameters.end(), "find Madina width parameter");
  for (const QString name : {"qaf.isol", "behshape.isol"}) {
    auto* glyph = font.glyphperName.value(name);
    require(glyph && glyph->getEdge(), "open Madina isolated glyph");
    GlyphParameterController dock(glyph);
    auto* axis = child<AxisEditor>(&dock, "lefttatweel");
    auto* slider = child<QSlider>(axis, "axisSlider");
    const auto limits = glyph->parameterRange(*parameter);
    const auto neutral = glyph->getPath();
    require(limits.first < limits.second && !neutral.isEmpty(), "Madina glyph has a variable outline");
    slider->triggerAction(QSlider::SliderSingleStepAdd);
    require(glyph->axis(parameter->key) == 0.01 && glyph->getPath() != neutral, "a hundredth updates the Madina outline");
    glyph->undoStack()->undo();
    require(glyph->getPath() == neutral, "undo restores the shape after a fine adjustment");
    for (const double limit : {limits.first, limits.second}) {
      if (limit == parameter->defaultValue) continue;
      slider->setValue(limit == limits.first ? slider->minimum() : slider->maximum());
      const auto edited = glyph->getPath();
      require(glyph->axis(parameter->key) == limit && edited != neutral, "the slider reaches the shipped limit and changes the outline");
      child<QToolButton>(axis, "axisReset")->click();
      require(glyph->getPath() == neutral, "reset restores the Madina outline");
      glyph->undoStack()->undo();
      require(glyph->axis(parameter->key) == limit && glyph->getPath() == edited, "undo restores the exact edited Madina outline");
      glyph->undoStack()->redo();
    }
  }
}

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QLocale::setDefault(QLocale::c());
  try {
    if (argc > 1) checkMadina(QString::fromLocal8Bit(argv[1]));
    else checkForm();
    std::cout << "Axis editor checks passed\n";
    return 0;
  } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
