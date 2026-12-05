/* SPDX-License-Identifier: MIT */
#pragma once

#include <QPair>
#include <QWidget>

class QDoubleSpinBox;
class QSlider;
class QToolButton;
struct ProjectParameter;

class AxisEditor : public QWidget {
  Q_OBJECT

public:
  AxisEditor(const ProjectParameter& axis, QPair<double, double> range, QWidget* parent = nullptr);
  void setValue(double value);

signals:
  void valueEdited(double value, bool continuesDrag);

private:
  void editValue(double value, bool continuesDrag = false);

  QSlider* slider_;
  QDoubleSpinBox* number_;
  QToolButton* reset_;
  QPair<double, double> range_;
  double defaultValue_;
  double ticksPerUnit_;
  bool editedInDrag_ = false;
};
