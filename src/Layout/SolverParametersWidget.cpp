#include "SolverParametersWidget.h"
#include "digitalkhatt/layout/OptParamValidation.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QOperatingSystemVersion>
#include <QPainter>
#include <QProxyStyle>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyleOption>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtMath>

#include <algorithm>
#include <utility>
#include <vector>

namespace {
namespace limits = digitalkhatt::layout::opt_param_limits;
using digitalkhatt::layout::OptParamRange;
constexpr int kDebounceMs = 150;
using Changed = void (SolverParametersWidget::*)();

QDoubleSpinBox* addDoubleRow(QFormLayout* form, const QString& label,
    const QString& key, double& field, OptParamRange<double> range, double step, int decimals,
    SolverParametersWidget* owner, Changed changed, const QString& tip = {},
    const QString& suffix = {}, double displayScale = 1.0) {
  field = std::clamp(field, range.minimum, range.maximum);
  auto* spin = new QDoubleSpinBox(owner);
  spin->setObjectName(key);
  spin->setDecimals(decimals);
  spin->setRange(range.minimum * displayScale, range.maximum * displayScale);
  spin->setSingleStep(step);
  spin->setKeyboardTracking(false);
  spin->setSuffix(suffix);
  spin->setValue(field * displayScale);
  spin->setToolTip(tip);
  form->addRow(label, spin);
  form->labelForField(spin)->setToolTip(tip);
  QObject::connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), owner,
      [&field, owner, changed, displayScale](double v) {
        field = v / displayScale;
        (owner->*changed)();
      });
  return spin;
}

QCheckBox* addToggleRow(QFormLayout* form, const QString& label,
    const QString& key, bool& field, SolverParametersWidget* owner, Changed changed,
    const QString& tip = {}) {
  auto* check = new QCheckBox(owner);
  check->setObjectName(key);
  check->setChecked(field);
  check->setToolTip(tip);
  form->addRow(label, check);
  form->labelForField(check)->setToolTip(tip);
  QObject::connect(check, &QCheckBox::toggled, owner,
      [&field, owner, changed](bool v) {
        field = v;
        (owner->*changed)();
      });
  return check;
}

void addIntRow(QFormLayout* form, const QString& label,
    const QString& key, int& field, OptParamRange<int> range, SolverParametersWidget* owner,
    Changed changed, const QString& tip = {}, const QString& zeroText = {}) {
  field = std::clamp(field, range.minimum, range.maximum);
  auto* spin = new QSpinBox(owner);
  spin->setObjectName(key);
  spin->setRange(range.minimum, range.maximum);
  spin->setKeyboardTracking(false);
  spin->setSpecialValueText(zeroText);
  spin->setValue(field);
  spin->setToolTip(tip);
  form->addRow(label, spin);
  QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), owner,
      [&field, owner, changed](int v) {
        field = v;
        (owner->*changed)();
      });
}

QFormLayout* makeForm(QWidget* parent) {
  auto* form = new QFormLayout(parent);
  form->setContentsMargins(8, 6, 8, 6);
  form->setVerticalSpacing(4);
  form->setFormAlignment(Qt::AlignTop);
  form->setRowWrapPolicy(QFormLayout::WrapLongRows);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  return form;
}

QWidget* addTab(QTabWidget* tabs, const QString& title) {
  auto* scroll = new QScrollArea(tabs);
  scroll->setWidgetResizable(true);
  auto* page = new QWidget(scroll);
  auto* layout = new QVBoxLayout(page);
  layout->setContentsMargins(6, 6, 6, 6);
  layout->setSpacing(6);
  layout->setAlignment(Qt::AlignTop);
  scroll->setWidget(page);
  tabs->addTab(scroll, title);
  return page;
}

}  // namespace

// Unlike QToolBox, every section may close and hidden pages reserve no height.
// The outer tab scrolls the actual content, without a second expanding viewport.
class SolverParametersWidget::Sections : public QWidget {
 public:
  explicit Sections(QWidget* parent) : QWidget(parent) {
    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(2);
    m_layout->setAlignment(Qt::AlignTop);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  }
  QWidget* addSection(const QString& title) {
    const int index = static_cast<int>(m_sections.size());
    auto* header = new QToolButton(this);
    header->setText(title);
    header->setCheckable(true);
    header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    header->setArrowType(Qt::RightArrow);
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(2, 2, 2, 4);
    layout->setSpacing(6);
    layout->setAlignment(Qt::AlignTop);
    page->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    page->hide();
    m_layout->addWidget(header);
    m_layout->addWidget(page);
    m_sections.push_back({header, page});
    connect(header, &QToolButton::clicked, this, [this, index]() {
      setCurrentIndex(m_current == index ? -1 : index);
    });
    return page;
  }
  void restore(const QString& name, int index) {
    setObjectName(name);
    for (int i = 0; i < static_cast<int>(m_sections.size()); ++i) {
      m_sections[i].header->setObjectName(name + ".header." + QString::number(i));
      m_sections[i].page->setObjectName(name + ".page." + QString::number(i));
    }
    setCurrentIndex(std::clamp(index, -1, static_cast<int>(m_sections.size()) - 1));
  }

  int currentIndex() const { return m_current; }

 private:
  struct Section { QToolButton* header; QWidget* page; };
  std::vector<Section> m_sections;
  QVBoxLayout* m_layout;
  int m_current = -1;
  void setCurrentIndex(int index) {
    m_current = index;
    for (int i = 0; i < static_cast<int>(m_sections.size()); ++i) {
      const bool open = i == index;
      m_sections[i].header->setChecked(open);
      m_sections[i].header->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
      m_sections[i].page->setVisible(open);
    }
    updateGeometry();
  }
};

namespace {

void addNote(QWidget* parent, const QString& text) {
  auto* note = new QLabel(text, parent);
  note->setWordWrap(true);
  note->setTextFormat(Qt::PlainText);
  static_cast<QVBoxLayout*>(parent->layout())->addWidget(note);
}

class ConstraintGroupStyle final : public QProxyStyle {
 public:
  using QProxyStyle::QProxyStyle;

  SubControl hitTestComplexControl(ComplexControl control, const QStyleOptionComplex* option,
                                   const QPoint& pos, const QWidget* widget) const override {
    if (control == CC_GroupBox) {
      return subControlRect(control, option, SC_GroupBoxCheckBox, widget).contains(pos)
                 ? SC_GroupBoxCheckBox : SC_None;
    }
    return QProxyStyle::hitTestComplexControl(control, option, pos, widget);
  }

#if defined(Q_OS_MACOS) && QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
  void drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                     QPainter* painter, const QWidget* widget) const override {
    const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option);
    if (element != PE_IndicatorCheckBox || !button ||
        !baseStyle()->inherits("QMacStyle") || QOperatingSystemVersion::current().majorVersion() < 27) {
      QProxyStyle::drawPrimitive(element, option, painter, widget);
      return;
    }
    if (button->rect.isEmpty()) return;

    // AppKit paints this native indicator in local coordinates on macOS 27.
    QStyleOptionButton local(*button);
    local.rect.moveTo(0, 0);
    const qreal scale = painter->device()->devicePixelRatioF();
    QImage image(qCeil(local.rect.width() * scale), qCeil(local.rect.height() * scale),
                 QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(scale);
    image.fill(Qt::transparent);
    QPainter imagePainter(&image);
    QProxyStyle::drawPrimitive(element, &local, &imagePainter, widget);
    imagePainter.end();
    painter->drawImage(button->rect.topLeft(), image);
  }
#endif
};

struct ConstraintForm { QGroupBox* box; QFormLayout* form; };
ConstraintForm addConstraint(QWidget* parent, const QString& title,
    const QString& key, bool& enabled, SolverParametersWidget* owner, Changed changed) {
  auto* box = new QGroupBox(title, parent);
  auto* style = new ConstraintGroupStyle(box->style()->objectName());
  style->setParent(box);
  box->setStyle(style);
  box->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  box->setObjectName(key);
  box->setCheckable(true);
  box->setChecked(enabled);
  auto* form = makeForm(box);
  static_cast<QVBoxLayout*>(parent->layout())->addWidget(box);
  QObject::connect(box, &QGroupBox::toggled, owner,
      [&enabled, owner, changed](bool v) {
        enabled = v;
        (owner->*changed)();
      });
  return {box, form};
}

}  // namespace

SolverParametersWidget::SolverParametersWidget(digitalkhatt::layout::OptParams& params, const QVariantMap& panel,
                                               QWidget* parent)
    : QWidget(parent), m_params(params) {
  m_debounce = new QTimer(this);
  m_debounce->setSingleShot(true);
  connect(m_debounce, &QTimer::timeout, this, &SolverParametersWidget::parametersChanged);
  auto* main = new QVBoxLayout(this);
  main->setContentsMargins(0, 0, 0, 0);
  auto* tabs = m_tabs = new QTabWidget(this);
  main->addWidget(tabs);
  auto& toggles = m_params.toggles;
  auto& comp = m_params.compliance;
  const auto changed = &SolverParametersWidget::scheduleChanged;
  const QString units = tr(" units");
  const QString percent = tr(" %");
  const QString softness = tr("XPBD compliance: 0 is rigid; larger values allow more deviation from this constraint.");
  auto compliance = [&](QFormLayout* form, const QString& label, const QString& key,
                        double& value, double maxV = 2.0, double step = 0.01, int decimals = 3) {
    addDoubleRow(form, label, key, value, {0, maxV}, step, decimals, this, changed, softness);
  };

  auto* placement = addTab(tabs, tr("Placement"));
  auto* solver = new QGroupBox(tr("Solver"), placement);
  auto* solverForm = makeForm(solver);
  addIntRow(solverForm, tr("Maximum iterations"), "maxIters", m_params.maxIters,
      {1, 200}, this, changed, tr("Upper limit on the number of XPBD iterations per page."));
  addDoubleRow(solverForm, tr("Convergence tolerance"), "tolCollision", m_params.tolCollision,
      {0.0, 50.0}, 0.1, 2, this, changed,
      tr("Early exit requires small applied corrections and acceptable remaining hard residuals."), units);
  static_cast<QVBoxLayout*>(placement->layout())->addWidget(solver);
  auto* constraints = m_placementSections = new Sections(placement);
  static_cast<QVBoxLayout*>(placement->layout())->addWidget(constraints);

  auto* collisionPage = constraints->addSection(tr("Collision avoidance"));
  auto gaps = addConstraint(collisionPage, tr("Resolve gaps and collisions"),
      "toggle.genericGapConstraint", toggles.genericGapConstraint, this, changed);
  QStringList collisionMarkNames;
  for (const auto& name : m_params.additionalCollisionMarks)
    collisionMarkNames.append(QString::fromStdString(name));
  auto* collisionMarks = m_collisionMarks = new QLineEdit(this);
  collisionMarks->setObjectName("additionalCollisionMarks");
  collisionMarks->setText(collisionMarkNames.join(", "));
  collisionMarks->setToolTip(tr("Treat these glyphs as movable marks for collision and spacing, retaining their font classification, advances and attached marks. Separate exact glyph names with commas or spaces. Clear the list to disable these additions."));
  gaps.form->addRow(tr("Additional collision marks"), collisionMarks);
  connect(collisionMarks, &QLineEdit::editingFinished, this, &SolverParametersWidget::updateCollisionMarks);
  addDoubleRow(gaps.form, tr("Same-word gap"), "sameWordGap", m_params.sameWordGap,
      limits::gap, 5.0, 1, this, changed,
      tr("Generic target clearance within one word. Dedicated stacks and the 40 / 10-unit attachment exceptions use their own gaps. Zero requests no extra clearance."), units);
  addDoubleRow(gaps.form, tr("Different-word gap"), "differentWordGap", m_params.differentWordGap,
      limits::gap, 5.0, 1, this, changed,
      tr("Target clearance between glyphs of different words, also retained as the ordinary minimum across lines. Word identity follows spaces in the glyph sequence, not mark positions. XPBD compliance can leave a residual."), units);
  addDoubleRow(gaps.form, tr("Different-line gap"), "differentLineGap", m_params.differentLineGap,
      limits::gap, 5.0, 1, this, changed,
      tr("Additional target clearance across lines when larger than the different-word gap. Zero disables only extra line spacing; ordinary different-word clearance still applies. Base glyphs remain fixed; gap forces act on marks. XPBD compliance can leave a residual."), units);
  addDoubleRow(gaps.form, tr("Extra line spacing compliance"),
      "compliance.extraLineSpacing", comp.extraLineSpacing, limits::extraLineSpacingCompliance, 0.1, 3, this, changed,
      tr("Softness of extra line spacing when the different-line gap exceeds the different-word gap. Higher values make the extra spacing yield more readily. Ordinary cross-line clearance retains compliance 0.1; zero makes the extra spacing rigid."));
  auto* gapRules = new QLabel(tr("Attachment exceptions: 40 units for selected marks on their alef, and 10 for the kasra / iqlab meem pair. Base glyphs remain fixed; gap forces act on marks."), gaps.box);
  gapRules->setWordWrap(true);
  gaps.form->addRow(gapRules);
  auto downward = addConstraint(collisionPage, tr("Downward escape for squeezed lower marks"),
      "toggle.downwardEscape", toggles.downwardEscape, this, changed);
  downward.box->setToolTip(tr("A soft downward response inside collision avoidance, independent of Reh/Waw placement. Applies to movable lower dots and kasra with persistent opposing contacts. Same-owner mark attachments do not count as squeezing. Centered marks with zero mobility stay fixed. Requires Resolve gaps and collisions and XPBD/Force."));
  auto& down = m_params.downwardEscape;
  addIntRow(downward.form, tr("Repeated collisions"),
      "downwardEscape.repeatedCollisions", down.repeatedCollisions, limits::repeatedCollisions, this, changed,
      tr("Number of consecutive stalled solver iterations with opposing contacts and less than 20 units of ink clearance. Improving or transient contacts restart the count. At least six solver iterations must remain when escape starts."));
  addDoubleRow(downward.form, tr("Maximum descent"),
      "downwardEscape.maxDescentPercent", down.maxDescentPercent, limits::descentPercent, 5, 1, this, changed,
      tr("Maximum extra downward movement from the adjusted initial position, as a percentage of the moving mark's ink height. 100% means one full mark height; 0 prevents extra descent. The base-relative limit also applies."), percent);
  addDoubleRow(downward.form, tr("Maximum depth below base"),
      "downwardEscape.maxBelowBasePercent", down.maxBelowBasePercent, limits::descentPercent, 5, 1, this, changed,
      tr("Maximum depth of the mark's TOP below its owning base's ink bottom, as a percentage of mark height. This prevents a mark escaping far below its own base; the closer of the two descent limits is used."), percent);
  const auto updateDownward = [downward, gaps]() {
    downward.box->setEnabled(gaps.box->isChecked());
  };
  connect(gaps.box, &QGroupBox::toggled, this, updateDownward);
  updateDownward();
  addNote(collisionPage, tr("Save Collision clearance is a separate reporting setting in the Reports tab."));

  auto* association = constraints->addSection(tr("Base association"));
  auto order = addConstraint(association, tr("Horizontal order"),
      "toggle.horizontalOrder", toggles.horizontalOrder, this, changed);
  addDoubleRow(order.form, tr("Own mark exposed"), "horizontalOrderSelfKeep", m_params.horizontalOrderSelfKeep,
      limits::fraction, 1.0, 2, this, changed,
      tr("Minimum proportion of each mark's width exposed on its own owner's side."), percent, 100.0);
  addDoubleRow(order.form, tr("Neighbor exposure threshold"), "horizontalOrderCrossKeep", m_params.horizontalOrderCrossKeep,
      limits::fraction, 1.0, 2, this, changed,
      tr("The exposed portion must also reach this proportion of the neighboring mark's width."), percent, 100.0);
  compliance(order.form, tr("Compliance"), "compliance.horizontalOrder", comp.horizontalOrder);
  auto vicinity = addConstraint(association, tr("Stay near base"),
      "toggle.baseVicinity", toggles.baseVicinity, this, changed);
  compliance(vicinity.form, tr("Left compliance"), "compliance.baseVicinityLeft", comp.baseVicinityLeft);
  compliance(vicinity.form, tr("Right compliance"), "compliance.baseVicinityRight", comp.baseVicinityRight);
  auto side = addConstraint(association, tr("Stay above / below"),
      "toggle.hardStayAboveBelow", toggles.hardStayAboveBelow, this, changed);
  compliance(side.form, tr("Above compliance"), "compliance.hardStayAbove", comp.hardStayAbove, 0.01, 0.0000001, 8);
  compliance(side.form, tr("Below compliance"), "compliance.hardStayBelow", comp.hardStayBelow, 0.01, 0.0000001, 8);

  auto* stacking = constraints->addSection(tr("Stacking and harakat"));
  auto stack = addConstraint(stacking, tr("Stack order"),
      "toggle.stackOrder", toggles.stackOrder, this, changed);
  compliance(stack.form, tr("Gap compliance"), "compliance.stackOrderGap", comp.stackOrderGap);
  compliance(stack.form, tr("Horizontal compliance"), "compliance.stackOrderXAlign", comp.stackOrderXAlign);
  auto lane = addConstraint(stacking, tr("Harakat height band"),
      "toggle.ylane", toggles.ylane, this, changed);
  compliance(lane.form, tr("Compliance"), "compliance.ylane", comp.ylane);

  auto* waqf = constraints->addSection(tr("Waqf placement"));
  auto waqfPlacement = addConstraint(waqf, tr("Position waqf marks"),
      "toggle.waqfPlacement", toggles.waqfPlacement, this, changed);
  addDoubleRow(waqfPlacement.form, tr("Minimum height above baseline"), "waqfMinHeight",
      m_params.waqfMinHeight, limits::waqfHeight, 10.0, 1, this, changed,
      tr("Minimum distance from the owning baseline to the bottom of waqf ink. Used by the initial search and safety floor. Base clearance and top-mark ordering may require a higher position."), units);
  compliance(waqfPlacement.form, tr("Minimum-height compliance"), "compliance.waqfMin", comp.waqfMin);
  compliance(waqfPlacement.form, tr("Maximum-height compliance"), "compliance.waqfMax", comp.waqfMax);
  addDoubleRow(waqfPlacement.form, tr("Maximum right offset"), "waqfHorizontalAlignmentBandPercent",
      m_params.waqfHorizontalAlignmentBandPercent, limits::allowancePercent, 5.0, 1, this, changed,
      tr("Right allowance from the owning base's left edge for initial search and outer association bounds, as a percentage of waqf width. No alignment target is applied inside the owner interval."), percent);
  waqfPlacement.box->setToolTip(tr("Searches for an initial ink-clear position. XPBD then applies clearance and safety bounds without preferred-height or horizontal-alignment springs. Escape fallback can be disabled separately."));
  addDoubleRow(waqfPlacement.form, tr("Maximum left target offset"), "waqfEscapeMaxLeftPercent", m_params.waqfEscapeMaxLeftPercent,
      limits::allowancePercent, 5.0, 2, this, changed, tr("Left allowance for the initial slot search and escape fallback, as a percentage of waqf width. Ordinary collision contacts may move the sign farther."), percent);
  auto* escape = addToggleRow(waqfPlacement.form, tr("Enable escape fallback"),
      "toggle.waqfEscape", toggles.waqfEscape, this, changed,
      tr("Adds a left/down escape preference if contacts stall or squeeze the waqf against an earlier line. Uncheck to keep the initial search and ordinary XPBD refinement without escape fallback."));
  auto* trigger = addDoubleRow(waqfPlacement.form, tr("Trigger clearance"), "waqfEscapeMinGap", m_params.waqfEscapeMinGap,
      limits::gap, 1.0, 2, this, changed,
      tr("Escape starts below this estimated clearance when progress stalls, or immediately for opposing contacts. An initial outline intersection with the previous line beside an owning top mark closer than this clearance also starts a soft escape before the first contact pass."), units);
  auto* leftStep = addDoubleRow(waqfPlacement.form, tr("Left step"), "waqfEscapeStepPercent", m_params.waqfEscapeStepPercent,
      limits::percent, 1.0, 2, this, changed, tr("Target advance per iteration, as a percentage of waqf width."), percent);
  auto* downStep = addDoubleRow(waqfPlacement.form, tr("Down step"), "waqfEscapeDownStepPercent", m_params.waqfEscapeDownStepPercent,
      limits::percent, 1.0, 2, this, changed, tr("Target advance per iteration, as a percentage of waqf height. The fallback holds its bounded target once the squeeze clears; no ordinary height target resumes."), percent);
  const auto updateEscape = [escape, waqfPlacement, gaps, trigger, leftStep, downStep]() {
    const bool available = waqfPlacement.box->isChecked() && gaps.box->isChecked();
    escape->setEnabled(available);
    const bool enabled = available && escape->isChecked();
    for (auto* spin : {trigger, leftStep, downStep}) {
      spin->setEnabled(enabled);
      waqfPlacement.form->labelForField(spin)->setEnabled(enabled);
    }
    waqfPlacement.form->labelForField(escape)->setEnabled(available);
  };
  connect(waqfPlacement.box, &QGroupBox::toggled, this, updateEscape);
  connect(gaps.box, &QGroupBox::toggled, this, updateEscape);
  connect(escape, &QCheckBox::toggled, this, updateEscape);
  updateEscape();

  auto* special = constraints->addSection(tr("Special placements"));
  auto behPlacement = addConstraint(special, tr("Reh / Waw followed by initial Beh"),
      "toggle.rehWawBehPlacement", toggles.rehWawBehPlacement, this, changed);
  behPlacement.box->setToolTip(tr("Applies only to lower marks on an initial Beh form immediately following Reh/Waw in the same word and line. Other Beh forms keep their ordinary constraints; this option does not add a global dot-kasra stack or below-bowl bound."));
  auto& beh = m_params.rehWaw;
  auto* behNote = new QLabel(tr("Dots and standalone kasra try the current gap, left tip, then below. Centered marks stay fixed. Initial positions are checked against surrounding ink; ordinary XPBD constraints then solve together. Below marks prefer their own base and the reference bottom, with softer neighboring-mark spacing."), behPlacement.box);
  behNote->setWordWrap(true);
  behPlacement.form->addRow(behNote);
  const auto fallbackTip = tr("A clear centered current gap is kept first. Used only when both that gap and the left slot fail. Checked: allow initial placement below Reh/Waw. Unchecked: keep the original input when neither slot fits. These switches apply to dots; standalone kasra always tries the local below fallback last.");
  addToggleRow(behPlacement.form, tr("One dot below tip"),
      "rehWaw.oneDotBelowTip", beh.oneDotBelowTip, this, changed, fallbackTip);
  addToggleRow(behPlacement.form, tr("Two dots below tip"),
      "rehWaw.twoDotsBelowTip", beh.twoDotsBelowTip, this, changed, fallbackTip);
  addDoubleRow(behPlacement.form, tr("Tip gap"), "rehWaw.tipGap", beh.tipGap,
      {0, 1000}, 1, 2, this, changed, tr("Preferred compact spacing to the reference Reh/Waw tip."), units);
  addDoubleRow(behPlacement.form, tr("Dot–kasra gap"), "rehWaw.dotKasraGap", beh.dotKasraGap,
      {0, 1000}, 1, 2, this, changed, tr("Vertical stacking gap for dots and kasra on the same Beh/Yeh."), units);
  addDoubleRow(behPlacement.form, tr("Compact ink clearance"), "rehWaw.compactGap", beh.compactGap,
      {0, 1000}, 1, 2, this, changed, tr("Used only to decide whether the current gap fits, checking all surrounding ink, including the owning Behshape, reference Reh/Waw and neighboring dots or kasra. Other ink clearance also applies to neighboring glyphs. After that gap fails, left placement uses Minimum left clearance and below placement uses Tip gap; this value no longer affects relocation or XPBD."), units);
  addDoubleRow(behPlacement.form, tr("Minimum left clearance"), "rehWaw.leftGap", beh.leftGap,
      {0, 1000}, 1, 2, this, changed, tr("Minimum horizontal gap from a left-positioned mark's right edge to Reh/Waw's leftmost tip. The mark's center is initially level with that tip."), units);
  addDoubleRow(behPlacement.form, tr("Preferred in-gap clearance"), "rehWaw.preferredGap", beh.preferredGap,
      {0, 1000}, 1, 2, this, changed, tr("Aim for this much clearance to both Behshape and Reh/Waw within the current gap. If it cannot fit, use the roomiest safe position there. This target does not force below-tip placement; Compact ink clearance remains the minimum."), units);
  addDoubleRow(behPlacement.form, tr("Other ink clearance"), "rehWaw.neighborGap", beh.neighborGap,
      {0, 1000}, 1, 2, this, changed, tr("Minimum outline clearance to other letters and marks, and to the owning Behshape after relocation. Below-tip fallback uses Below mark clearance for same-line neighboring marks, with softer ordinary spacing."), units);
  addDoubleRow(behPlacement.form, tr("Allowed overhang"), "rehWaw.overhangPercent", beh.overhangPercent,
      {0, 100}, 1, 1, this, changed, tr("Maximum left-slot overhang beyond Behshape, as a percentage of the moving mark's width."), percent);
  addDoubleRow(behPlacement.form, tr("Overhang cap"), "rehWaw.overhangLimit", beh.overhangLimit,
      {0, 1000}, 1, 2, this, changed, tr("Absolute cap on the allowed left-slot overhang."), units);
  compliance(behPlacement.form, tr("Kasra horizontal compliance"), "compliance.rehWawKasraFollow", comp.rehWawKasraFollow);
  addDoubleRow(behPlacement.form, tr("Below mark clearance"), "rehWaw.belowMarkGap", beh.belowMarkGap,
      {0, 1000}, 1, 2, this, changed, tr("Minimum outline clearance to neighboring marks when selecting an initial below-tip fallback. After initial placement, ordinary XPBD constraints solve together using Below mark spacing compliance; this value is not enforced by a final projection."), units);
  compliance(behPlacement.form, tr("Below mark spacing compliance"), "compliance.rehWawBelowMarkGap", comp.rehWawBelowMarkGap);
  compliance(behPlacement.form, tr("Below bottom compliance"), "compliance.rehWawBelowBottom", comp.rehWawBelowBottom);
  auto pair = addConstraint(special, tr("Kasra / iqlab meem pair"),
      "toggle.matchMarkPosition", toggles.matchMarkPosition, this, changed);
  compliance(pair.form, tr("Compliance"), "compliance.matchMarkPosition", comp.matchMarkPosition);
  auto bowl = addConstraint(special, tr("Bowl-mark clusters"),
      "toggle.bowlCluster", toggles.bowlCluster, this, changed);
  compliance(bowl.form, tr("Compliance"), "compliance.bowlCluster", comp.bowlCluster);
  auto squeeze = addConstraint(special, tr("Center squeezed marks"),
      "toggle.squeezeCenter", toggles.squeezeCenter, this, changed);
  compliance(squeeze.form, tr("Compliance"), "compliance.squeezeCenter", comp.squeezeCenter);
  constraints->restore("ui.placementSection", panel.value("placementSection", 0).toInt());

  auto* reports = addTab(tabs, tr("Reports"));
  auto* collectBox = new QGroupBox(tr("Collection"), reports);
  auto* collectForm = makeForm(collectBox);
  addToggleRow(collectForm, tr("Collect placement violations"), "toggle.reportViolations",
      toggles.reportViolations, this, changed, tr("Enable violation reporting when generating the Mushaf."));
  static_cast<QVBoxLayout*>(reports->layout())->addWidget(collectBox);
  addNote(reports, tr("These settings select and interpret report findings; they do not change placement forces."));
  auto* reportSections = m_reportSections = new Sections(reports);
  static_cast<QVBoxLayout*>(reports->layout())->addWidget(reportSections);
  auto* selection = reportSections->addSection(tr("Finding selection"));
  auto* selectionFormWidget = new QWidget(selection);
  auto* selectionForm = makeForm(selectionFormWidget);
  static_cast<QVBoxLayout*>(selection->layout())->addWidget(selectionFormWidget);
  addToggleRow(selectionForm, tr("Only new / worsened findings"), "reportOnlyChanged",
      m_params.reportOnlyChanged, this, changed, tr("Structural findings remain included."));
  addDoubleRow(selectionForm, tr("Minimum excess severity"), "minViolationSeverity", m_params.minViolationSeverity,
      {0.0, 10000.0}, 1.0, 3, this, changed, tr("Exclude non-structural findings below this severity after allowed slack."), units);
  addIntRow(selectionForm, tr("Maximum findings"), "reportMaxFindings", m_params.reportMaxFindings,
      {0, 1000000}, this, changed, tr("Limit for the whole report, after filtering and sorting."), tr("Unlimited"));
  if (!digitalkhatt::layout::isValidReportSort(m_params.reportSort))
    m_params.reportSort = digitalkhatt::layout::OptParams{}.reportSort;
  auto* sort = new QComboBox(selectionFormWidget);
  sort->addItem(tr("Largest excess severity"), "severity");
  sort->addItem(tr("Review priority, then severity"), "priority");
  sort->setCurrentIndex(sort->findData(QString::fromStdString(m_params.reportSort)));
  sort->setToolTip(tr("Critical structural findings are always sorted first."));
  selectionForm->addRow(tr("Sort order"), sort);
  connect(sort, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, sort](int) {
    m_params.reportSort = sort->currentData().toString().toStdString();
    scheduleChanged();
  });

  auto* diagnostics = reportSections->addSection(tr("Diagnostic types"));
  auto gapReport = addConstraint(diagnostics, tr("Collision / gap findings"),
      "toggle.reportGenericGap", toggles.reportGenericGap, this, changed);
  auto* saveCollision = addToggleRow(gapReport.form, tr("Use Save Collision check"),
      "reportGenericGapCollisionsOnly", m_params.reportGenericGapCollisionsOnly, this, changed,
      tr("Use filled-ink geometry and the clearance below. When unchecked, report solver-proxy gap residuals instead."));
  auto* clearance = addDoubleRow(gapReport.form, tr("Save Collision clearance"),
      "collisionReportMinGap", m_params.collisionReportMinGap, limits::gap, 1.0, 2, this, changed,
      tr("Reporting threshold for the Save Collision ink check."), units);
  gapReport.form->labelForField(clearance)->setEnabled(m_params.reportGenericGapCollisionsOnly);
  clearance->setEnabled(m_params.reportGenericGapCollisionsOnly);
  connect(saveCollision, &QCheckBox::toggled, this, [gapReport, clearance](bool checked) {
    gapReport.form->labelForField(clearance)->setEnabled(checked);
    clearance->setEnabled(checked);
  });
  auto* extra = new QWidget(diagnostics);
  auto* extraForm = makeForm(extra);
  static_cast<QVBoxLayout*>(diagnostics->layout())->addWidget(extra);
  addToggleRow(extraForm, tr("Placement audit"), "toggle.reportPlacementAudit", toggles.reportPlacementAudit,
      this, changed, tr("Read-only checks of mark side, classification and base association."));
  addToggleRow(extraForm, tr("Soft target residuals"), "toggle.reportSoftResiduals", toggles.reportSoftResiduals,
      this, changed, tr("Include residuals of placement preferences such as alignment and desired height."));
  addToggleRow(extraForm, tr("Waqf height-bound residuals"), "toggle.reportWaqfBounds", toggles.reportWaqfBounds,
      this, changed, tr("Include residuals of the solver's waqf floor and ceiling constraints."));

  auto* allowances = reportSections->addSection(tr("Reporting allowances"));
  auto* allowanceWidget = new QWidget(allowances);
  auto* allowanceForm = makeForm(allowanceWidget);
  static_cast<QVBoxLayout*>(allowances->layout())->addWidget(allowanceWidget);
  addDoubleRow(allowanceForm, tr("Base vicinity: marks"), "baseVicinityMarkTolerancePercent", m_params.baseVicinityMarkTolerancePercent,
      limits::percent, 1.0, 2, this, changed, tr("Allowed overflow beyond the vicinity boundary, as a percentage of mark width."), percent);
  addDoubleRow(allowanceForm, tr("Base vicinity: dots"), "baseVicinityDotTolerancePercent", m_params.baseVicinityDotTolerancePercent,
      limits::percent, 1.0, 2, this, changed, tr("Allowed overflow beyond the vicinity boundary, as a percentage of dot width."), percent);
  addDoubleRow(allowanceForm, tr("Waqf: left drift"), "waqfLeftDriftTolerancePercent", m_params.waqfLeftDriftTolerancePercent,
      limits::allowancePercent, 5.0, 2, this, changed, tr("Allowed left drift, as a percentage of waqf width."), percent);
  addDoubleRow(allowanceForm, tr("Waqf: right drift"), "waqfRightDriftTolerancePercent", m_params.waqfRightDriftTolerancePercent,
      limits::allowancePercent, 5.0, 2, this, changed, tr("Allowed right drift, as a percentage of waqf width."), percent);
  addDoubleRow(allowanceForm, tr("Waqf: previous-line margin"), "waqfPreviousLineMarginPercent", m_params.waqfPreviousLineMarginPercent,
      limits::percent, 1.0, 2, this, changed, tr("Required margin below the previous baseline, as a percentage of line spacing."), percent);
  addDoubleRow(allowanceForm, tr("Proxy gap slack multiplier"), "complianceResidualMargin", m_params.complianceResidualMargin,
      {0.0, 100.0}, 0.05, 2, this, changed,
      tr("Multiplier on expected compliance slack for solver-proxy gap findings. Actual intersections remain reportable; Save Collision mode does not use this allowance."));
  reportSections->restore("ui.reportSection", panel.value("reportSection", 0).toInt());

  auto* advanced = addTab(tabs, tr("Advanced"));
  auto* search = new QGroupBox(tr("Collision candidate search"), advanced);
  auto* searchForm = makeForm(search);
  addDoubleRow(searchForm, tr("Bounding-box padding"), "broadphasePadding", m_params.broadphasePadding,
      {0.0, 10000.0}, 1.0, 1, this, changed,
      tr("Minimum expansion of each glyph's bounding box for contact search. The effective padding is also at least half the largest target gap."), units);
  static_cast<QVBoxLayout*>(advanced->layout())->addWidget(search);
  addNote(advanced, tr("Search coverage expands automatically for configured gap targets. Extra padding increases candidate checks. The default minimum padding is 140 units."));
  static_cast<QVBoxLayout*>(advanced->layout())->addStretch(1);
  tabs->setCurrentIndex(std::clamp(panel.value("tab", 0).toInt(), 0, tabs->count() - 1));

  auto* save = new QPushButton(tr("Save Settings"), this);
  save->setObjectName("saveSolverSettings");
  save->setToolTip(tr("Save the current Mushaf settings for this font."));
  main->addWidget(save, 0, Qt::AlignRight);
  connect(save, &QPushButton::clicked, this, &SolverParametersWidget::saveSettingsRequested);
}

void SolverParametersWidget::commitEdits() {
  for (auto* spin : m_tabs->findChildren<QAbstractSpinBox*>()) spin->interpretText();
  updateCollisionMarks();
}

QVariantMap SolverParametersWidget::panelState() const {
  return {{"tab", m_tabs->currentIndex()},
          {"placementSection", m_placementSections->currentIndex()},
          {"reportSection", m_reportSections->currentIndex()}};
}

void SolverParametersWidget::updateCollisionMarks() {
  std::vector<std::string> names;
  for (const auto& name : m_collisionMarks->text().split(QRegularExpression("[,\\s]+"), Qt::SkipEmptyParts)) {
    const auto value = name.toStdString();
    if (std::find(names.begin(), names.end(), value) == names.end()) names.push_back(value);
  }
  if (names == m_params.additionalCollisionMarks) return;
  m_params.additionalCollisionMarks = std::move(names);
  scheduleChanged();
}

void SolverParametersWidget::scheduleChanged() {
  m_debounce->start(kDebounceMs);
}
