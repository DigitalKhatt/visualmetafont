/*
 * Copyright (c) 2015-2020 DigitalKhatt contributors
 * SPDX-License-Identifier: MIT
 * See LICENSE in the repository root for the full license text.
 */

#ifndef MAINWINDOWS_H
#define MAINWINDOWS_H

#include <QtCore>
#include <QtGui>
#include <QtWidgets>

#include "contouritem.hpp"
#include "glyph.hpp"
#include "glyphscene.hpp"
#include "glyphview.hpp"
#include "pairitem.hpp"

class MetaPostEditor;

class GlyphWindow : public QMainWindow {
  Q_OBJECT

 public:
  GlyphWindow(Glyph* glyph);
  ~GlyphWindow() override;

 public slots:
  void executeCommands();
  void glyphChanged(QString name);
  bool loadFile(const QString&);
  void showEvent(QShowEvent* event) Q_DECL_OVERRIDE;
  void resizeEvent(QResizeEvent* event) Q_DECL_OVERRIDE;
  void changeEvent(QEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private slots:
  void about();
  void importImage();
  void enableFill(bool enable);
  void fillContour(bool fill);
  void pointerGroupClicked(int id);
  void showAnchors(bool checked);

 private:
  MP_options* _mp_options;
  MP _mp_instance;

  // QSvgWidget * svgWidget ;
  QScrollArea* propertiesScroll_;

  MetaPostEditor* mpostEdit = nullptr;
  QTimer dragSourceTimer_;
  void synchronizeDrawingSource();
  QLabel* selectionCount_ = nullptr;
  QAction* undoAction = nullptr;
  QAction* redoAction = nullptr;
  QWidget* undoEditor(bool redo) const;
  void updateUndoActions();
  void updateModifiedState();
  void updateWindowTitle();
  void updateSourceTopology();
  void drawingSelectionChanged();

  QPlainTextEdit *logOutput, *infoOutput;

  QTabWidget* tabWidget;
  QPushButton* executeButton;
  QVBoxLayout* mainLayout;

  GlyphView* glyphView;
  GlyphScene* scene;

  Glyph* glyph;

  void createActions();
  void createStatusBar();
  void createDockWindows();
  void initializeImageFileDialog(QFileDialog& dialog, QFileDialog::AcceptMode acceptMode);
  bool save();
  void closeEvent(QCloseEvent* event);
  bool maybeSave();
  void writeSettings();
  void createUndoView();
  void createPathView();
  void generatePropertiesView();
  void updateWindowMenu();

  QMenu* viewMenu;
  QMenu* itemMenu;
  QMenu* windowMenu;

  QPointer<QUndoStack> undoStack;
  QUndoView* undoView;
  QDockWidget* dockProperties = nullptr;
  QDockWidget* dockUndo;
  QDockWidget* dockPath;
  QDockWidget* metapostCode;

  // toolbar
  QToolBar* fileToolBar;
  QToolBar* editToolBar;
  QToolBar* pointerToolbar;
  QPushButton* anchorsButton = nullptr;
  QTreeWidget* layersView = nullptr;
  QCheckBox* finalPositionsControl = nullptr;
  bool dockLayoutInitialized_ = false;
  void createLayersView();
  void refreshLayersView();
  void createAnchorsView();
  void refreshAnchorsView();
  void syncAnchorSelection(const QString& key);
  QTreeWidget* anchorsView = nullptr;
  QLineEdit* anchorFilter = nullptr;
  QComboBox* anchorLabelMode = nullptr;
  QCheckBox* anchorMaster = nullptr;
  QPushButton* onlySelectedAnchor = nullptr;
  QPushButton* resetOffset = nullptr;

  QButtonGroup* pointerTypeGroup;
};

#endif  // MAINWINDOWS_H
