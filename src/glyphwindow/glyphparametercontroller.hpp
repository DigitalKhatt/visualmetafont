/*
 * Copyright (c) 2015-2020 DigitalKhatt contributors
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <QHash>
#include <QWidget>
#include <functional>

class Glyph;
class QFormLayout;
class QPushButton;
class QVariant;
class QVBoxLayout;

class GlyphParameterController : public QWidget {
  Q_OBJECT

public:
  explicit GlyphParameterController(QWidget* parent = nullptr);
  GlyphParameterController(Glyph* glyph, QWidget* parent = nullptr);
  void setGlyph(Glyph* glyph);
  int axisControlsHeight(int width) const;

private:
  using RefreshEditor = std::function<void(const QVariant&)>;
  void rebuildForm();
  void glyphChanged(const QString& name);
  void addProperty(QFormLayout* form, const QString& name, const QVariant& value, bool writable);
  void addRow(QFormLayout* form, const QString& name, const QString& label, QWidget* editor, RefreshEditor refresh);
  void editProperty(const QString& name, const QVariant& value);
  void resetAxes();

  Glyph* glyph_ = nullptr;
  QVBoxLayout* axisControls_;
  QFormLayout* detailsForm_;
  QFormLayout* axesForm_;
  QFormLayout* parametersForm_;
  QPushButton* resetAll_;
  QHash<QString, RefreshEditor> editors_;
};
