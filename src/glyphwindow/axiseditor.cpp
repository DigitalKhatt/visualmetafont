/* SPDX-License-Identifier: MIT */
#include "axiseditor.hpp"
#include "projectmetadata.hpp"

#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QStyleFactory>
#include <QToolButton>
#include <algorithm>
#include <cmath>
#include <limits>

AxisEditor::AxisEditor(const ProjectParameter& axis, QPair<double, double> range, QWidget* parent)
    : QWidget(parent), slider_(new QSlider(Qt::Horizontal, this)), number_(new QDoubleSpinBox(this)),
      reset_(new QToolButton(this)), range_(range), defaultValue_(axis.defaultValue) {
  setToolTip(tr("Internal parameter • params%1 • default %2\n%3")
      .arg(axis.metaPostIndex).arg(defaultValue_).arg(axis.description));
  auto* layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(reset_);
  layout->addWidget(slider_, 1);
  layout->addWidget(number_);
  setFocusProxy(slider_);

  reset_->setObjectName("axisReset");
  reset_->setText(QStringLiteral("↺"));
  reset_->setAccessibleName(tr("Reset %1").arg(axis.label));
  reset_->setToolTip(tr("Reset to %1").arg(defaultValue_));

  slider_->setObjectName("axisSlider");
  slider_->setAccessibleName(tr("%1 slider").arg(axis.label));
#ifdef Q_OS_MAC
  // Keep the handle and track in the same paint pass during fast drags.
  if (auto* style = QStyleFactory::create("Fusion")) {
    style->setParent(slider_);
    slider_->setStyle(style);
  }
#endif
  slider_->setMinimumWidth(slider_->sizeHint().width());
  number_->setDecimals(2);
  // Give the slider the precision of the numeric field while keeping its
  // full span representable as an int for large design coordinates.
  constexpr int tickLimit = std::numeric_limits<int>::max() / 2;
  const double extent = std::max({1.0, std::abs(range.first), std::abs(range.second)});
  ticksPerUnit_ = std::min(std::pow(10.0, number_->decimals()), tickLimit / extent);
  const int first = qRound(range.first * ticksPerUnit_);
  int last = qRound(range.second * ticksPerUnit_);
  if (range.first < range.second && first == last) ++last;
  slider_->setRange(first, last);
  slider_->setSingleStep(1);
  const double pageTicks = std::min(double(tickLimit), 10 * axis.step * ticksPerUnit_);
  slider_->setPageStep(std::max(1, qRound(pageTicks)));

  number_->setObjectName("axisValue");
  number_->setAccessibleName(tr("%1 value").arg(axis.label));
  number_->setAlignment(Qt::AlignRight);
  number_->setRange(range.first, range.second);
  number_->setSingleStep(axis.step);
  number_->setKeyboardTracking(false);
  setValue(defaultValue_);

  connect(slider_, &QSlider::sliderPressed, this, [this] { editedInDrag_ = false; });
  connect(slider_, &QSlider::valueChanged, this, [this](int tick) {
    const bool continuesDrag = slider_->isSliderDown() && editedInDrag_;
    editedInDrag_ = slider_->isSliderDown();
    double value = tick / ticksPerUnit_;
    if (tick == slider_->minimum()) value = range_.first;
    if (tick == slider_->maximum()) value = range_.second;
    editValue(value, continuesDrag);
  });
  connect(number_, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
          [this](double value) { editValue(value); });
  connect(reset_, &QToolButton::clicked, this, [this] { editValue(defaultValue_); });
}

void AxisEditor::setValue(double value) {
  const QSignalBlocker blockSlider(slider_);
  const QSignalBlocker blockNumber(number_);
  const double bounded = std::clamp(value, range_.first, range_.second);
  int tick = qRound(bounded * ticksPerUnit_);
  if (bounded == range_.second) tick = slider_->maximum();
  slider_->setValue(tick);
  number_->setValue(bounded);
  reset_->setEnabled(value != defaultValue_);
}

void AxisEditor::editValue(double value, bool continuesDrag) {
  value = std::clamp(value, range_.first, range_.second);
  setValue(value);
  emit valueEdited(value, continuesDrag);
}
