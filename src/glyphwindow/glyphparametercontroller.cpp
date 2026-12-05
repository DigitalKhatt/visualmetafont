/*
 * Copyright (c) 2015-2020 DigitalKhatt contributors
 * SPDX-License-Identifier: MIT
 */
#include "glyphparametercontroller.hpp"
#include "axiseditor.hpp"
#include "glyph.hpp"

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMetaProperty>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>
#include <limits>
#include <utility>

namespace {
QFormLayout* makeForm(QWidget* parent = nullptr) {
  auto* form = new QFormLayout(parent);
  form->setContentsMargins(0, 0, 0, 0);
  form->setRowWrapPolicy(QFormLayout::WrapLongRows);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  return form;
}

QDoubleSpinBox* makeNumberBox(QWidget* parent) {
  auto* box = new QDoubleSpinBox(parent);
  box->setRange(std::numeric_limits<double>::lowest(), std::numeric_limits<double>::max());
  box->setKeyboardTracking(false);
  return box;
}

template <typename Box, typename Number>
void displayNumber(Box* box, Number value) {
  const QSignalBlocker blocker(box);
  box->setValue(value);
}
}

GlyphParameterController::GlyphParameterController(QWidget* parent)
    : GlyphParameterController(nullptr, parent) {}

GlyphParameterController::GlyphParameterController(Glyph* glyph, QWidget* parent)
    : QWidget(parent), axisControls_(new QVBoxLayout), axesForm_(makeForm()), parametersForm_(makeForm()),
      resetAll_(new QPushButton(tr("Reset internal parameters"), this)) {
  auto* details = new QWidget(this);
  detailsForm_ = makeForm(details);
  details->hide();
  auto* toggle = new QToolButton(this);
  toggle->setObjectName("toggleGlyphDetails");
  toggle->setText(tr("Glyph details"));
  toggle->setCheckable(true);
  toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  toggle->setArrowType(Qt::RightArrow);
  connect(toggle, &QToolButton::toggled, details, [toggle, details](bool open) {
    toggle->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
    details->setVisible(open);
  });

  resetAll_->setObjectName("resetDesignAxes");
  resetAll_->setEnabled(false);
  auto* layout = new QVBoxLayout(this);
  layout->addLayout(axisControls_);
  axisControls_->addWidget(toggle, 0, Qt::AlignLeft);
  axisControls_->addWidget(details);
  axisControls_->addLayout(axesForm_);
  layout->addWidget(resetAll_);
  layout->addLayout(parametersForm_);
  layout->addStretch();
  connect(resetAll_, &QPushButton::clicked, this, &GlyphParameterController::resetAxes);
  setGlyph(glyph);
}

int GlyphParameterController::axisControlsHeight(int width) const {
  const auto margins = layout()->contentsMargins();
  const int contentsWidth = qMax(0, width - margins.left() - margins.right());
  const int height = axisControls_->hasHeightForWidth() ? axisControls_->heightForWidth(contentsWidth)
                                                        : axisControls_->sizeHint().height();
  return margins.top() + height + margins.bottom();
}

void GlyphParameterController::setGlyph(Glyph* glyph) {
  if (glyph_ == glyph) return;
  if (glyph_) disconnect(glyph_, nullptr, this, nullptr);
  glyph_ = glyph;
  if (glyph_) {
    connect(glyph_, &Glyph::valueChanged, this, &GlyphParameterController::glyphChanged);
    connect(glyph_, &QObject::destroyed, this, [this] { setGlyph(nullptr); });
  }
  rebuildForm();
}

void GlyphParameterController::rebuildForm() {
  editors_.clear();
  for (auto* form : {detailsForm_, axesForm_, parametersForm_}) {
    while (form->rowCount()) form->removeRow(form->rowCount() - 1);
  }
  resetAll_->setEnabled(glyph_ != nullptr);
  if (!glyph_) return;

  const auto* meta = glyph_->metaObject();
  for (int i = meta->propertyOffset(); i < meta->propertyCount(); ++i) {
    const auto property = meta->property(i);
    const QString name = QString::fromLatin1(property.name());
    if (name == "source" || name == "parameters" || name == "body" || name == "verbatim") continue;
    addProperty(detailsForm_, name, property.read(glyph_), property.isWritable());
  }
  for (const auto& axis : glyph_->font->project.internalParameters()) {
    if (!axis.visible || glyph_->property(axis.key.toUtf8()).userType() != qMetaTypeId<Glyph::AxisType>()) continue;
    auto* editor = new AxisEditor(axis, glyph_->parameterRange(axis), this);
    connect(editor, &AxisEditor::valueEdited, this, [this, key = axis.key](double value, bool continuesDrag) {
      if (editors_.contains(key) && glyph_->axis(key) != value)
        glyph_->setPropertyWithUndo(key, QVariant::fromValue(Glyph::AxisType{value}), continuesDrag);
    });
    addRow(axesForm_, axis.key, axis.label, editor, [editor](const QVariant& value) {
      editor->setValue(value.value<Glyph::AxisType>().value);
    });
  }
  for (const auto& [name, param] : glyph_->params) {
    const auto value = glyph_->property(name.toLatin1());
    if (value.isValid() && !editors_.contains(name)) addProperty(parametersForm_, name, value, true);
  }
}

void GlyphParameterController::addRow(QFormLayout* form, const QString& name, const QString& label,
                                     QWidget* editor, RefreshEditor refresh) {
  editor->setObjectName(name);
  editor->setAccessibleName(label);
  form->addRow(label, editor);
  refresh(glyph_->property(name.toLatin1()));
  editors_.insert(name, std::move(refresh));
}

void GlyphParameterController::addProperty(QFormLayout* form, const QString& name, const QVariant& value, bool writable) {
  auto* parent = form->parentWidget();
  if (writable && value.type() == QVariant::String) {
    auto* edit = new QLineEdit(parent);
    connect(edit, &QLineEdit::textEdited, this, [this, name](const QString& text) { editProperty(name, text); });
    addRow(form, name, name, edit, [edit](const QVariant& v) {
      if (edit->text() != v.toString()) edit->setText(v.toString());
    });
  } else if (writable && value.type() == QVariant::Int) {
    auto* box = new QSpinBox(parent);
    box->setRange(std::numeric_limits<int>::min(), std::numeric_limits<int>::max());
    box->setKeyboardTracking(false);
    connect(box, qOverload<int>(&QSpinBox::valueChanged), this, [this, name](int n) { editProperty(name, n); });
    addRow(form, name, name, box, [box](const QVariant& v) { displayNumber(box, v.toInt()); });
  } else if (writable && value.type() == QVariant::Double) {
    auto* box = makeNumberBox(parent);
    connect(box, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, name](double n) { editProperty(name, n); });
    addRow(form, name, name, box, [box](const QVariant& v) { displayNumber(box, v.toDouble()); });
  } else if (writable && value.type() == QVariant::PointF) {
    auto* field = new QWidget(parent);
    auto* layout = new QHBoxLayout(field);
    layout->setContentsMargins(0, 0, 0, 0);
    auto coordinate = [&](const QString& label, auto setter) {
      auto* box = makeNumberBox(field);
      box->setPrefix(label + " ");
      box->setAccessibleName(name + " " + label);
      layout->addWidget(box);
      connect(box, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, name, setter](double n) {
        if (!editors_.contains(name)) return;
        auto point = glyph_->property(name.toLatin1()).toPointF();
        (point.*setter)(n);
        editProperty(name, point);
      });
      return box;
    };
    auto* x = coordinate(tr("X"), &QPointF::setX);
    auto* y = coordinate(tr("Y"), &QPointF::setY);
    field->setFocusProxy(x);
    addRow(form, name, name, field, [x, y](const QVariant& v) {
      displayNumber(x, v.toPointF().x());
      displayNumber(y, v.toPointF().y());
    });
  } else {
    auto* text = new QLabel(parent);
    text->setTextFormat(Qt::PlainText);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    addRow(form, name, name == "sourceFile" ? tr("Source file") : name, text, [text](const QVariant& v) {
      text->setText(v.canConvert<QString>() ? v.toString() : QStringLiteral("—"));
    });
  }
}

void GlyphParameterController::glyphChanged(const QString& name) {
  if (name == "source") {
    rebuildForm();
    return;
  }
  const auto it = editors_.constFind(name);
  if (it != editors_.cend()) it.value()(glyph_->property(name.toLatin1()));
}

void GlyphParameterController::editProperty(const QString& name, const QVariant& value) {
  if (editors_.contains(name) && glyph_->property(name.toLatin1()) != value)
    glyph_->setPropertyWithUndo(name, value);
}

void GlyphParameterController::resetAxes() {
  if (!glyph_) return;
  auto* stack = glyph_->undoStack();
  bool started = false;
  for (const auto& axis : glyph_->font->project.internalParameters()) {
    if (glyph_->axis(axis.key) == axis.defaultValue) continue;
    if (!started) {
      stack->beginMacro(resetAll_->text());
      started = true;
    }
    glyph_->setPropertyWithUndo(axis.key, QVariant::fromValue(Glyph::AxisType{axis.defaultValue}));
  }
  if (started) stack->endMacro();
}
