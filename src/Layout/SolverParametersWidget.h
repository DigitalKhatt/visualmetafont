#pragma once

#include <QVariantMap>
#include <QWidget>

#include <digitalkhatt/layout/OptParams.h>

class QLineEdit;
class QTabWidget;
class QTimer;

// Dock-hosted panel for tuning digitalkhatt::layout::OptParams live and
// toggling individual XPBD constraints on/off to see their isolated effect
// on the current page. Edits the referenced OptParams in place and emits
// parametersChanged() (debounced) so the caller can re-render.
class SolverParametersWidget : public QWidget {
  Q_OBJECT

 public:
  explicit SolverParametersWidget(digitalkhatt::layout::OptParams& params, const QVariantMap& panelState,
                                  QWidget* parent = nullptr);
  void commitEdits();
  QVariantMap panelState() const;

 signals:
  void parametersChanged();
  void saveSettingsRequested();

 private:
  class Sections;
  digitalkhatt::layout::OptParams& m_params;
  QTabWidget* m_tabs;
  Sections* m_placementSections;
  Sections* m_reportSections;
  QLineEdit* m_collisionMarks;
  QTimer* m_debounce;

  void updateCollisionMarks();
  void scheduleChanged();
};
