#include "LookupPatternEditor.h"

#include <QtWidgets>
#include <QtSvg/QGraphicsSvgItem>
#include <QtSvg/QSvgRenderer>
#include <algorithm>
#include <functional>
#include <tuple>

#include "GlyphRenderingQt.h"
#include "GlyphVis.h"
#include "LookupCaseGallery.h"
#include "Lookup.h"
#include "Subtable.h"
#include "LookupProofBrowser.h"
#include "LookupInkGaps.h"
#include "digitalkhatt/geometry/geometry.h"
#include "OtLayout.h"
using namespace digitalkhatt::layout;
class LookupProofView final : public QGraphicsView {
 public:
  explicit LookupProofView(QGraphicsScene* scene) : QGraphicsView(scene) {
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  }
  void fit() {
    automatic_ = true;
    if (!sceneRect().isEmpty()) fitInView(sceneRect(), Qt::KeepAspectRatio);
  }
  void zoom(double multiplier) {
    automatic_ = false;
    scale(multiplier, multiplier);
  }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QGraphicsView::resizeEvent(event);
    if (automatic_) fit();
  }

 private:
  bool automatic_ = true;
};
namespace {
class OffsetCommand final : public QUndoCommand {
  OtLayout& layout_;
  LookupAnchorChanges* changes_;
  AnchorTarget target_;
  std::optional<Point> before_, after_;
  quint64 gesture_;

 public:
  OffsetCommand(OtLayout& layout, LookupAnchorChanges* changes, AnchorTarget target,
                std::optional<Point> after, quint64 gesture = 0)
      : layout_(layout),
        changes_(changes),
        target_(std::move(target)),
        before_(anchorAdjustment(layout_, target_)),
        after_(after),
        gesture_(gesture) {
    setText(
        QObject::tr("Adjust %1 / %2")
            .arg(QString::fromStdString(target_.glyph), QString::fromStdString(target_.markClass)));
  }
  int id() const override { return gesture_ ? 0x4b484154 : -1; }
  bool mergeWith(const QUndoCommand* other) override {
    auto* next = dynamic_cast<const OffsetCommand*>(other);
    if (!next || !gesture_ || gesture_ != next->gesture_ || !(target_ == next->target_))
      return false;
    after_ = next->after_;
    return true;
  }
  void apply(std::optional<Point> value) {
    setAnchorAdjustment(layout_, target_, value);
    emit changes_->anchorChanged(QString::fromStdString(target_.glyph));
  }
  void redo() override { apply(after_); }
  void undo() override { apply(before_); }
};
struct GestureHandlers {
  std::function<bool()> begin;
  std::function<void(Point)> move;
  std::function<void()> end;
};
// The scene items stay alive throughout a gesture. Updated shaping drives their
// geometry; rebuilding the scene from a mouseMoveEvent would delete the grabber.
template <class Base>
class DragItem final : public Base {
  QPointF start_;
  bool active_ = false;
  GestureHandlers handlers_;

 public:
  explicit DragItem(GestureHandlers handlers) : handlers_(std::move(handlers)) {
    this->setAcceptedMouseButtons(Qt::LeftButton);
    this->setCursor(Qt::SizeAllCursor);
  }

 protected:
  void mousePressEvent(QGraphicsSceneMouseEvent* e) override {
    start_ = e->scenePos();
    active_ = handlers_.begin();
    if (active_)
      e->accept();
    else
      e->ignore();
  }
  void mouseMoveEvent(QGraphicsSceneMouseEvent* e) override {
    if (!active_) {
      e->ignore();
      return;
    }
    const auto delta = e->scenePos() - start_;
    handlers_.move(Point{qRound(delta.x()), qRound(delta.y())});
    e->accept();
  }
  void mouseReleaseEvent(QGraphicsSceneMouseEvent* e) override {
    if (!active_) {
      e->ignore();
      return;
    }
    const auto delta = e->scenePos() - start_;
    handlers_.move(Point{qRound(delta.x()), qRound(delta.y())});
    active_ = false;
    handlers_.end();
    e->accept();
  }
};
QString pointText(Point p) { return QString("(%1, %2)").arg(p.x()).arg(p.y()); }
GlyphParameters boundedWidth(OtLayout& layout, std::uint16_t code, GlyphParameters p) {
  const auto& name = layout.resolveGlyphInstance(code).sourceGlyph->name;
  const auto it = layout.expandableGlyphs.find(name);
  if (it == layout.expandableGlyphs.end()) return {};
  p.lefttatweel = std::clamp(p.lefttatweel, it->second.minLeft, it->second.maxLeft);
  p.righttatweel = std::clamp(p.righttatweel, it->second.minRight, it->second.maxRight);
  return p;
}
}  // namespace
LookupPatternEditor::LookupPatternEditor(OtLayout& layout, const QString& lookup, QUndoStack* undo,
                                         QWidget* parent, const QList<QString>& pages, int currentPage,
                                         const QString& fontDir, const QString& corpusName)
    : QWidget(parent), layout_(layout), lookup_(lookup.toStdString()), undo_(undo) {
  setObjectName("lookupPatternEditor");
  changes_ =
      undo_->findChild<LookupAnchorChanges*>("lookupAnchorChanges", Qt::FindDirectChildrenOnly);
  if (!changes_) {
    changes_ = new LookupAnchorChanges(undo_);
    changes_->setObjectName("lookupAnchorChanges");
  }
  connect(changes_, &LookupAnchorChanges::anchorChanged, this, &LookupPatternEditor::anchorChanged);
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(5, 5, 5, 5);
  auto* header = new QHBoxLayout;
  auto* title = new QLabel(lookup.toHtmlEscaped());
  auto titleFont = title->font();
  titleFont.setBold(true);
  title->setFont(titleFont);
  header->addWidget(title, 1);
  auto* relatives = new QToolButton;
  relatives->setText(tr("Related lookups"));
  relatives->setPopupMode(QToolButton::InstantPopup);
  auto* connections = new QMenu(relatives);
  std::set<std::string> callers, children;
  for (const auto* node : layout_.lookups) {
    for (auto* table : node->subtables) {
      const auto* chain = dynamic_cast<ChainingSubtable*>(table);
      if (!chain) continue;
      for (const auto& r : chain->compiledRule.lookupRecords) {
        const auto child = inspectorLookupReference(layout_, node->name, r.lookupName);
        if (node->name == lookup_) children.insert(child);
        if (child == lookup_) callers.insert(node->name);
      }
    }
  }
  for (const auto* group : {&callers, &children}) {
    if (group->empty()) continue;
    connections->addSection(group == &callers ? tr("Called by") : tr("Calls"));
    for (const auto& name : *group) {
      auto* action = connections->addAction(QString::fromStdString(name));
      connect(action, &QAction::triggered, this, [this, action] { emit lookupRequested(action->text()); });
    }
  }
  relatives->setMenu(connections);
  relatives->setVisible(!connections->isEmpty());
  header->addWidget(relatives);
  auto* filters = new QHBoxLayout;
  rules_ = new QComboBox(this);
  rules_->setObjectName("rulePatternSelector");
  rules_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  rules_->setMinimumContentsLength(18);
  filters->addWidget(rules_, 1);
  filters->addWidget(new QLabel(tr("Per page")));
  caseLimit_ = new QComboBox;
  caseLimit_->setObjectName("patternCaseLimit");
  caseLimit_->addItem("1000", qulonglong(1000));
  caseLimit_->addItem("10000", qulonglong(10000));
  caseLimit_->addItem(tr("All"), qulonglong(0));
  filters->addWidget(caseLimit_);
  auto* maximize = new QPushButton(tr("Maximize"));
  maximize->setObjectName("maximizeLookupEditor");
  header->addWidget(maximize);
  connect(maximize, &QPushButton::clicked, this, [this, maximize] {
    if (window()->isMaximized()) {
      window()->showNormal();
      maximize->setText(tr("Maximize"));
    } else {
      window()->showMaximized();
      maximize->setText(tr("Restore"));
    }
  });
  auto* save = new QPushButton(tr("Save adjustments"));
  save->setObjectName("saveLookupAdjustments");
  save->setShortcut(QKeySequence::Save);
  header->addWidget(save);
  outer->addLayout(header);
  auto* split = new QSplitter(this);
  outer->addWidget(split, 1);
  auto* listPane = new QWidget;
  auto* listLayout = new QVBoxLayout(listPane);
  listLayout->setContentsMargins(0, 0, 0, 0);
  listLayout->addLayout(filters);
  auto* explanation =
      new QLabel(tr("Compiled glyph combinations. Use Text examples to see which occur in Arabic."));
  explanation->setWordWrap(true);
  listLayout->addWidget(explanation);
  cases_ = new LookupCaseGallery;
  listLayout->addWidget(cases_, 1);
  auto* paging = new QHBoxLayout;
  auto* previous = new QPushButton(tr("Previous"));
  previous->setObjectName("previousPatternPage");
  auto* next = new QPushButton(tr("Next"));
  next->setObjectName("nextPatternPage");
  count_ = new QLabel;
  paging->addWidget(previous);
  paging->addWidget(next);
  listLayout->addLayout(paging);
  listLayout->addWidget(count_);
  tabs_ = new QTabWidget;
  tabs_->setObjectName("lookupSources");
  proofs_ = new LookupProofBrowser(layout_, lookup, pages, currentPage, fontDir, corpusName);
  tabs_->addTab(proofs_, tr("Text examples"));
  tabs_->addTab(listPane, tr("Rule combinations"));
  tabs_->setCurrentWidget(pages.isEmpty() ? listPane : static_cast<QWidget*>(proofs_));
  split->addWidget(tabs_);
  auto* detail = new QWidget;
  auto* detailLayout = new QVBoxLayout(detail);
  detailLayout->setContentsMargins(2, 0, 0, 0);
  auto* targets = new QHBoxLayout;
  attachment_ = new QComboBox;
  attachment_->setObjectName("patternAttachment");
  targets->addWidget(attachment_, 1);
  owner_ = new QPushButton(tr("Open owning lookup"));
  targets->addWidget(owner_);
  connect(owner_, &QPushButton::clicked, this, [this] {
    if (auto a = target(AnchorRole::Base)) emit lookupRequested(QString::fromStdString(a->lookup));
  });
  detailLayout->addLayout(targets);
  auto* parameters = new QHBoxLayout;
  variationRole_ = new QComboBox;
  variationRole_->setObjectName("patternVariationGlyph");
  variationRole_->addItems({tr("Stretch base"), tr("Stretch mark")});
  parameters->addWidget(variationRole_);
  auto spin = [&](QString label, QString name, double minimum, double maximum, double value) {
    parameters->addWidget(new QLabel(label));
    auto* s = new QDoubleSpinBox;
    s->setObjectName(name);
    s->setRange(minimum, maximum);
    s->setDecimals(2);
    s->setSingleStep(.25);
    s->setValue(value);
    parameters->addWidget(s);
    return s;
  };
  left_ = spin(tr("Left Δ"), "patternLeft", -60, 60, 0);
  right_ = spin(tr("Right Δ"), "patternRight", -60, 60, 0);
  for (auto* control : {left_, right_})
    control->setToolTip(
        tr("Width change from the starting shape. Text examples retain width supplied by the joining "
           "context."));
  widthOptions_ = new QWidget;
  auto* widths = new QVBoxLayout(widthOptions_);
  widths->setContentsMargins(0, 0, 0, 0);
  widths->addLayout(parameters);
  auto* options = new QHBoxLayout;
  preceding_ = new QCheckBox(tr("Earlier positioning"));
  preceding_->setObjectName("patternPreceding");
  preceding_->setChecked(true);
  compare_ = new QCheckBox(tr("Compare variations"));
  compare_->setObjectName("comparePatternVariations");
  options->addWidget(preceding_);
  options->addWidget(compare_);
  auto* defaults = new QPushButton(tr("Default parameters"));
  options->addWidget(defaults);
  widths->addLayout(options);
  detailLayout->addWidget(widthOptions_);
  scene_ = new QGraphicsScene(this);
  scene_->setObjectName("lookupPatternScene");
  view_ = new LookupProofView(scene_);
  view_->setObjectName("lookupPatternView");
  view_->setRenderHints(QPainter::Antialiasing);
  view_->setMinimumSize(320, 260);
  view_->setDragMode(QGraphicsView::ScrollHandDrag);
  view_->setBackgroundBrush(Qt::white);
  detailLayout->addWidget(view_, 1);
  view_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(view_, &QWidget::customContextMenuRequested, this, [this](const QPoint& point) {
    for (auto* item : view_->items(point)) {
      const auto name = item->data(1).toString();
      if (name.isEmpty()) continue;
      QMenu menu;
      if (menu.exec(view_->viewport()->mapToGlobal(point), menu.addAction(tr("Open glyph %1").arg(name))))
        emit glyphEditRequested(name);
      break;
    }
  });
  reference_ = new QLabel;
  reference_->setObjectName("proofReference");
  reference_->setWordWrap(true);
  auto* proofBar = new QHBoxLayout;
  proofBar->addWidget(reference_, 1);
  previous_ = new QCheckBox(tr("Previous mark"));
  previous_->setToolTip(tr("Overlay the mark outline from just before your last edit in this example."));
  previous_->setEnabled(false);
  proofBar->addWidget(previous_);
  connect(previous_, &QCheckBox::toggled, this, [this] { renderPreview(false); });
  for (const auto& label : {tr("−"), tr("+"), tr("Fit")}) {
    auto* zoom = new QToolButton;
    zoom->setText(label);
    proofBar->addWidget(zoom);
    connect(zoom, &QToolButton::clicked, this, [this, label] {
      if (label == tr("Fit"))
        view_->fit();
      else {
        const double multiplier = label == "+" ? 1.25 : .8;
        view_->zoom(multiplier);
      }
    });
  }
  detailLayout->addLayout(proofBar);
  gaps_ = new QLabel;
  gaps_->setObjectName("outlineClearances");
  gaps_->setWordWrap(true);
  detailLayout->addWidget(gaps_);
  auto* gapBar = new QHBoxLayout;
  slice_ = new QComboBox;
  for (int level : {25, 50, 75}) slice_->addItem(tr("%1% of mark height").arg(level), level / 100.);
  slice_->setCurrentIndex(1);
  slice_->setToolTip(
      tr("Measure the horizontal space to the nearest ink on either side at this height above the bottom "
         "of the mark."));
  horizontal_ = new QLabel;
  horizontal_->setWordWrap(true);
  guides_ = new QCheckBox(tr("Show guides"));
  guides_->setChecked(true);
  gapBar->addWidget(slice_);
  gapBar->addWidget(horizontal_, 1);
  gapBar->addWidget(guides_);
  detailLayout->addLayout(gapBar);
  connect(slice_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { updateInkGaps(); });
  connect(guides_, &QCheckBox::toggled, this, [this] { renderPreview(false); });
  auto* scopeBar = new QHBoxLayout;
  scopeBar->addWidget(new QLabel(tr("Move the mark by editing")));
  scope_ = new QComboBox;
  scope_->setObjectName("anchorEditScope");
  scope_->addItems({tr("The attachment on this base"), tr("The anchor on this mark")});
  scopeBar->addWidget(scope_, 1);
  detailLayout->addLayout(scopeBar);
  scopeNote_ = new QLabel;
  scopeNote_->setObjectName("anchorEditScopeNote");
  scopeNote_->setWordWrap(true);
  detailLayout->addWidget(scopeNote_);
  auto adjustmentRow = [&](QString label, QString xName, QString yName, QString resetName,
                           AnchorRole role) {
    auto* pane = new QWidget;
    anchorRows_[role == AnchorRole::Base ? 0 : 1] = pane;
    auto* row = new QHBoxLayout(pane);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(new QLabel(label));
    auto* x = new QSpinBox;
    auto* y = new QSpinBox;
    x->setObjectName(xName);
    y->setObjectName(yName);
    for (auto* spin : {x, y}) {
      spin->setRange(-10000, 10000);
      row->addWidget(spin);
    }
    auto* reset = new QPushButton(tr("Reset"));
    reset->setObjectName(resetName);
    row->addWidget(reset);
    auto* edit = new QPushButton(tr("Open glyph…"));
    row->addWidget(edit);
    detailLayout->addWidget(pane);
    const auto apply = [this, role, x, y] { applyOffset(role, Point{x->value(), y->value()}); };
    connect(x, &QSpinBox::editingFinished, this, apply);
    connect(y, &QSpinBox::editingFinished, this, apply);
    connect(reset, &QPushButton::clicked, this, [this, role] { applyOffset(role, std::nullopt); });
    connect(edit, &QPushButton::clicked, this, [this, role] {
      if (auto t = target(role)) emit glyphEditRequested(QString::fromStdString(t->glyph));
    });
    return std::pair{x, y};
  };
  std::tie(offsetX_, offsetY_) = adjustmentRow(tr("Base X / Y"), "anchorOffsetX", "anchorOffsetY",
                                               "resetAnchorAdjustment", AnchorRole::Base);
  std::tie(markOffsetX_, markOffsetY_) =
      adjustmentRow(tr("Mark X / Y"), "markAnchorOffsetX", "markAnchorOffsetY",
                    "resetMarkAnchorAdjustment", AnchorRole::Mark);
  moveBar_ = new QWidget;
  auto* move = new QHBoxLayout(moveBar_);
  move->setContentsMargins(0, 0, 0, 0);
  move->addWidget(new QLabel(tr("Drag the teal mark or nudge it")));
  const auto nudgeButton = [&](QString arrow, Point delta, Qt::Key key) {
    auto* button = new QToolButton;
    button->setText(arrow);
    button->setToolTip(tr("Move ink 1 FU. Hold Shift for 10 FU."));
    move->addWidget(button);
    auto action = [this, delta](int step) { nudge(Point{delta.x() * step, delta.y() * step}); };
    connect(button, &QToolButton::clicked, this,
            [action] { action(QApplication::keyboardModifiers() & Qt::ShiftModifier ? 10 : 1); });
    for (int step : {1, 10}) {
      auto* shortcut =
          new QShortcut(QKeySequence(int(key) | (step == 10 ? int(Qt::ShiftModifier) : 0)), view_);
      shortcut->setContext(Qt::WidgetShortcut);
      connect(shortcut, &QShortcut::activated, this, [action, step] { action(step); });
    }
  };
  nudgeButton("←", {-1, 0}, Qt::Key_Left);
  nudgeButton("→", {1, 0}, Qt::Key_Right);
  nudgeButton("↑", {0, 1}, Qt::Key_Up);
  nudgeButton("↓", {0, -1}, Qt::Key_Down);
  move->addStretch();
  detailLayout->addWidget(moveBar_);
  auto* history = new QHBoxLayout;
  auto* undoButton = new QToolButton;
  undoButton->setDefaultAction(undo_->createUndoAction(this, tr("Undo")));
  auto* redoButton = new QToolButton;
  redoButton->setDefaultAction(undo_->createRedoAction(this, tr("Redo")));
  for (auto* button : {undoButton, redoButton}) addAction(button->defaultAction());
  undoButton->defaultAction()->setShortcuts(QKeySequence::Undo);
  redoButton->defaultAction()->setShortcuts(QKeySequence::Redo);
  history->addWidget(undoButton);
  history->addWidget(redoButton);
  status_ = new QLabel;
  status_->setObjectName("patternAppliedStatus");
  status_->setWordWrap(true);
  history->addWidget(status_, 1);
  detailLayout->addLayout(history);
  source_ = new QLabel;
  source_->setObjectName("anchorResolutionSource");
  source_->setWordWrap(true);
  source_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  detailLayout->addWidget(source_);
  auto* more = new QToolButton;
  more->setText(tr("Glyphs and rule details"));
  more->setCheckable(true);
  more->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  more->setArrowType(Qt::RightArrow);
  detailLayout->addWidget(more);
  auto* details = new QWidget;
  auto* detailsBox = new QVBoxLayout(details);
  detailsBox->setContentsMargins(0, 0, 0, 0);
  ruleDetails_ = new QLabel;
  ruleDetails_->setWordWrap(true);
  ruleDetails_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  detailsBox->addWidget(ruleDetails_);
  glyphList_ = new QTreeWidget;
  glyphList_->setRootIsDecorated(false);
  glyphList_->setAlternatingRowColors(true);
  glyphList_->setHeaderLabels({tr("Glyph"), tr("UTF-16 offset"), tr("X"), tr("Y"), tr("Advance"),
                               tr("Left width"), tr("Right width")});
  glyphList_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  glyphList_->setToolTip(
      tr("Double-click a glyph to open its design. Coordinates and advances are in font units."));
  glyphList_->setMaximumHeight(145);
  detailsBox->addWidget(glyphList_);
  detailLayout->addWidget(details);
  details->hide();
  connect(more, &QToolButton::toggled, this, [=](bool open) {
    details->setVisible(open);
    more->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
  });
  connect(glyphList_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
    emit glyphEditRequested(item->data(0, Qt::UserRole).toString());
  });
  split->addWidget(detail);
  split->setStretchFactor(1, 2);
  split->setSizes({475, 850});
  if (!layout_.lookups.at(layout_.lookupsIndexByName.at(lookup_))->isGsubLookup())
    patterns_ = lookupPatterns(layout_, lookup_);
  rules_->addItem(tr("All groups"));
  for (const auto& p : patterns_)
    rules_->addItem(
        QString::fromStdString(p.subtable + (p.markClass.empty() ? "" : " / " + p.markClass)));
  connect(rules_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
    page_ = 0;
    loadCases();
  });
  connect(caseLimit_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
    page_ = 0;
    loadCases();
  });
  connect(cases_, &LookupCaseGallery::currentChanged, this, [this] {
    if (!textMode()) {
      forgetInk();
      renderPreview();
    }
  });
  connect(proofs_, &LookupProofBrowser::sampleChanged, this, [this] {
    if (textMode()) {
      forgetInk();
      renderPreview();
    }
  });
  connect(tabs_, &QTabWidget::currentChanged, this, [this] {
    forgetInk();
    if (textMode())
      proofs_->activate();
    else
      proofs_->pause();
    renderPreview();
  });
  connect(scope_, qOverload<int>(&QComboBox::currentIndexChanged), this,
          [this] { updateTargetControls(); });
  connect(previous, &QPushButton::clicked, this, [this] {
    if (page_) {
      --page_;
      loadCases();
    }
  });
  connect(next, &QPushButton::clicked, this, [this] {
    if (rules_->currentIndex() >= 0 && totalCases() > 0 &&
        page_ < ((totalCases() - 1) / pageSize())) {
      ++page_;
      loadCases();
    }
  });
  for (auto* s : {left_, right_})
    connect(s, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] {
      forgetInk();
      cases_->invalidatePreviews();
      renderPreview();
    });
  connect(attachment_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
    forgetInk();
    renderPreview();
  });
  connect(variationRole_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
    forgetInk();
    cases_->invalidatePreviews();
    renderPreview();
  });
  connect(preceding_, &QCheckBox::toggled, this, [this] {
    forgetInk();
    cases_->invalidatePreviews();
    renderPreview();
  });
  connect(compare_, &QCheckBox::toggled, this, [this] { renderPreview(); });
  connect(defaults, &QPushButton::clicked, this, [this] {
    QSignalBlocker a(left_), b(right_);
    left_->setValue(0);
    right_->setValue(0);
    forgetInk();
    cases_->invalidatePreviews();
    renderPreview();
  });
  connect(save, &QPushButton::clicked, this, &LookupPatternEditor::saveRequested);
  connect(this, &LookupPatternEditor::draggingChanged, save, &QPushButton::setDisabled);
  loadCases();
  if (patterns_.empty()) tabs_->setCurrentWidget(proofs_);
  if (textMode()) proofs_->activate();
  renderPreview();
}
quint64 LookupPatternEditor::totalCases() const {
  if (rules_->currentIndex() > 0) return patterns_.at(rules_->currentIndex() - 1).combinations();
  quint64 total = 0;
  for (const auto& p : patterns_) {
    const auto n = p.combinations();
    if (n > std::numeric_limits<quint64>::max() - total) return std::numeric_limits<quint64>::max();
    total += n;
  }
  return total;
}
std::pair<const LookupPattern*, quint64> LookupPatternEditor::patternCase(quint64 index) const {
  if (rules_->currentIndex() > 0) return {&patterns_.at(rules_->currentIndex() - 1), index};
  for (const auto& p : patterns_) {
    const auto n = p.combinations();
    if (index < n) return {&p, index};
    index -= n;
  }
  throw std::out_of_range("Pattern case");
}
quint64 LookupPatternEditor::pageSize() const {
  const auto limit = caseLimit_->currentData().toULongLong();
  return limit ? limit : std::max<quint64>(1, totalCases());
}
QString LookupPatternEditor::caseText(quint64 index) const {
  if (rules_->currentIndex() < 0 || index >= cases_->count()) return {};
  QStringList names;
  const auto [pattern, local] = patternCase(page_ * pageSize() + index);
  for (auto code : pattern->sequence(local))
    names << QString::fromStdString(layout_.glyphNamePerCode.at(code));
  return names.join(" · ");
}
void LookupPatternEditor::loadCases() {
  if (patterns_.empty() || rules_->currentIndex() < 0) {
    cases_->setCases(0, {});
    findChild<QPushButton*>("previousPatternPage")->setEnabled(false);
    findChild<QPushButton*>("nextPatternPage")->setEnabled(false);
    count_->setText(tr("No supported positioning rules"));
    status_->setText(tr("Mark attachment and contextual positioning lookups are supported."));
    return;
  }
  const auto total = totalCases();
  const auto begin = page_ * pageSize();
  const auto count = std::min<quint64>(pageSize(), total - begin);
  count_->setText(tr("%1–%2 of %3 cases")
                      .arg(qulonglong(begin + 1))
                      .arg(qulonglong(begin + count))
                      .arg(qulonglong(total)));
  cases_->setCases(count, [this](quint64 index) { return renderCase(index); });
  findChild<QPushButton*>("previousPatternPage")->setEnabled(page_ > 0);
  findChild<QPushButton*>("nextPatternPage")->setEnabled(count < total - begin);
}
LookupCaseThumbnail LookupPatternEditor::renderCase(quint64 index) {
  LookupCaseThumbnail result;
  result.label = caseText(index);
  const auto [pattern, local] = patternCase(page_ * pageSize() + index);
  const auto& p = *pattern;
  const auto sequence = p.sequence(local);
  for (auto code : sequence) {
    result.glyphDependencies.insert(QString::fromStdString(layout_.glyphNamePerCode.at(code)));
    result.glyphDependencies.insert(
        QString::fromStdString(layout_.resolveGlyphInstance(code).sourceGlyph->name));
  }
  std::vector<GlyphParameters> parameters(sequence.size());
  auto preview =
      previewLookupPattern(layout_, lookup_, sequence, parameters, preceding_->isChecked());
  if (!currentParameters().isDefault() && !preview.attachments.empty()) {
    const auto& a = preview.attachments.front();
    const auto index = variationRole_->currentIndex() == 0 ? a.base : a.mark;
    parameters[index] = boundedWidth(layout_, sequence.at(index), currentParameters());
    preview = previewLookupPattern(layout_, lookup_, sequence, parameters, preceding_->isChecked());
  }
  result.path.setFillRule(Qt::WindingFill);
  for (const auto& g : preview.glyphs) {
    auto path = digitalkhatt::qt::pathForGlyph(*layout_.getGlyph(g.code, g.parameters));
    path.translate(g.x, g.y);
    result.path.addPath(path);
  }
  result.applied = std::find(preview.appliedSubtables.begin(), preview.appliedSubtables.end(),
                             p.subtableIndex) != preview.appliedSubtables.end();
  if (!result.applied) result.label += tr(" · rule not applied");
  return result;
}
GlyphParameters LookupPatternEditor::currentParameters() const {
  GlyphParameters p;
  p.lefttatweel = left_->value();
  p.righttatweel = right_->value();
  return p;
}
LookupPatternEditor::~LookupPatternEditor() {
  if (drag_ && drag_->macro) undo_->endMacro();
}
bool LookupPatternEditor::textMode() const { return tabs_->currentWidget() == proofs_; }
const ProofWord* LookupPatternEditor::selectedText() const {
  return textMode() ? proofs_->selected() : nullptr;
}
void LookupPatternEditor::openExample(const ProofWord& word) {
  tabs_->setCurrentWidget(proofs_);
  proofs_->openExample(word);
}
void LookupPatternEditor::setCorpus(const QList<QString>& pages, int page, const QString& name) {
  proofs_->setCorpus(pages, page, name);
}
void LookupPatternEditor::stopPreview() {
  // The window is deleted on the next event-loop turn. Stop callbacks before
  // the owner reloads the feature tables and discards their undo history.
  rendering_ = true;
  if (drag_) endDrag();
  proofs_->pause();
  cases_->setCases(0, {});
}
AnchorRole LookupPatternEditor::editRole() const {
  return scope_->currentIndex() == 0 ? AnchorRole::Base : AnchorRole::Mark;
}
void LookupPatternEditor::refreshPreview() {
  forgetInk();
  proofs_->invalidate();
  cases_->invalidatePreviews();
  if (drag_)
    updateScenePreview();
  else
    renderPreview();
}
std::optional<AnchorTarget> LookupPatternEditor::target(AnchorRole role) const {
  const int index = attachment_->currentIndex();
  if (index < 0 || std::size_t(index) >= preview_.attachments.size()) return std::nullopt;
  const auto& a = preview_.attachments[index];
  const auto glyphIndex = role == AnchorRole::Base ? a.base : a.mark;
  if (glyphIndex >= preview_.glyphs.size()) return std::nullopt;
  return AnchorTarget{a.lookup, a.markClass,
                      layout_.glyphNamePerCode.at(preview_.glyphs[glyphIndex].code), a.subtable,
                      role};
}
void LookupPatternEditor::anchorChanged(const QString& glyph) {
  proofs_->invalidate();
  cases_->invalidateGlyph(glyph);
  const bool affected = std::any_of(sequence_.begin(), sequence_.end(), [&](auto code) {
    return QString::fromStdString(layout_.glyphNamePerCode.at(code)) == glyph ||
           QString::fromStdString(layout_.resolveGlyphInstance(code).sourceGlyph->name) == glyph;
  });
  if (!affected) return;
  try {
    if (drag_)
      updateScenePreview();
    else
      renderPreview(false);
  } catch (const std::exception& e) {
    status_->setText(QString::fromUtf8(e.what()));
  }
}
void LookupPatternEditor::clearPreview() {
  sceneRows_.clear();
  scene_->clear();
  baseRing_ = markDot_ = baseDefault_ = markDefault_ = nullptr;
  baseGuide_ = markGuide_ = nullptr;
  leftGap_ = rightGap_ = nullptr;
  sequence_.clear();
  preview_ = {};
  editable_ = false;
  QSignalBlocker block(attachment_);
  attachment_->clear();
  gaps_->clear();
  horizontal_->clear();
  reference_->clear();
  source_->clear();
  glyphList_->clear();
  ruleDetails_->clear();
  updateTargetControls();
}
void LookupPatternEditor::renderPreview(bool fitView) {
  if (rendering_ || drag_) return;
  const bool real = textMode();
  preceding_->setVisible(!real);
  if (real ? !proofs_->selected()
           : rules_->currentIndex() < 0 || cases_->currentIndex() >= cases_->count()) {
    clearPreview();
    status_->setText(real ? tr("Choose a word or inspect Arabic text above.")
                          : tr("No compiled positioning combinations for this lookup."));
    return;
  }
  rendering_ = true;
  struct Guard {
    bool& value;
    ~Guard() { value = false; }
  } guard{rendering_};
  const auto oldCenter = view_->mapToScene(view_->viewport()->rect().center());
  const auto oldTransform = view_->transform();
  try {
    const LookupPattern* pattern = nullptr;
    PatternPreview initial;
    if (real) {
      initial = proofs_->preview();
      sequence_.clear();
      for (const auto& g : initial.glyphs) sequence_.push_back(g.code);
    } else {
      const auto [p, local] = patternCase(page_ * pageSize() + cases_->currentIndex());
      pattern = p;
      sequence_ = p->sequence(local);
      initial =
          previewLookupPattern(layout_, lookup_, sequence_, std::vector<GlyphParameters>(sequence_.size()),
                               preceding_->isChecked());
    }
    std::vector<GlyphParameters> parameters(sequence_.size());
    const int selected = std::clamp(attachment_->currentIndex(), 0,
                                    std::max(0, int(initial.attachments.size()) - 1));
    if (!initial.attachments.empty() && !currentParameters().isDefault()) {
      const auto& a = initial.attachments[selected];
      const auto index = variationRole_->currentIndex() == 0 ? a.base : a.mark;
      parameters[index] =
          real ? currentParameters() : boundedWidth(layout_, sequence_.at(index), currentParameters());
    }
    preview_ = currentParameters().isDefault() || initial.attachments.empty()
                   ? std::move(initial)
                   : (real ? proofs_->preview(parameters)
                           : previewLookupPattern(layout_, lookup_, sequence_, parameters,
                                                  preceding_->isChecked()));
    {
      QSignalBlocker blocker(attachment_);
      attachment_->clear();
      for (const auto& a : preview_.attachments)
        attachment_->addItem(QString::fromStdString(
            layout_.glyphNamePerCode.at(preview_.glyphs[a.base].code) + " → " +
            layout_.glyphNamePerCode.at(preview_.glyphs[a.mark].code) + " / " + a.markClass));
      if (attachment_->count())
        attachment_->setCurrentIndex(std::min(selected, attachment_->count() - 1));
    }
    const bool applied =
        preview_.selectedLookupApplied &&
        (real || std::find(preview_.appliedSubtables.begin(), preview_.appliedSubtables.end(),
                           pattern->subtableIndex) != preview_.appliedSubtables.end());
    editable_ = applied && !preview_.attachments.empty();
    glyphList_->clear();
    glyphList_->headerItem()->setText(1, real ? tr("UTF-16 offset") : tr("Rule index"));
    for (const auto& g : preview_.glyphs) {
      const auto name = QString::fromStdString(layout_.glyphNamePerCode.at(g.code));
      auto* glyphRow = new QTreeWidgetItem(
          glyphList_, {name, QString::number(g.cluster), QString::number(g.x), QString::number(g.y),
                       QString::number(g.advance), QString::number(g.parameters.lefttatweel),
                       QString::number(g.parameters.righttatweel)});
      glyphRow->setData(0, Qt::UserRole,
                        QString::fromStdString(layout_.resolveGlyphInstance(g.code).sourceGlyph->name));
      if (real && proofs_->affected(g.cluster)) glyphRow->setForeground(0, QColor("#007d75"));
    }
    ruleDetails_->clear();
    if (pattern) {
      QStringList slotsBefore, inputs, slotsAfter, invoked;
      for (size_t i = 0; i < sequence_.size(); ++i) {
        auto& slot = i < pattern->inputBegin                         ? slotsBefore
                     : i < pattern->inputBegin + pattern->inputCount ? inputs
                                                                     : slotsAfter;
        slot << QString::fromStdString(layout_.glyphNamePerCode.at(sequence_[i]));
      }
      auto* lookup = layout_.lookups.at(layout_.lookupsIndexByName.at(lookup_));
      if (auto* chain = dynamic_cast<ChainingSubtable*>(lookup->subtables.at(pattern->subtableIndex)))
        for (const auto& record : chain->compiledRule.lookupRecords)
          invoked << tr("input %1 → %2")
                         .arg(record.position + 1)
                         .arg(QString::fromStdString(
                             inspectorLookupReference(layout_, lookup_, record.lookupName)));
      QStringList details;
      if (!slotsBefore.isEmpty()) details << tr("Before · %1").arg(slotsBefore.join(", "));
      details << tr("Input · %1").arg(inputs.join(", "));
      if (!slotsAfter.isEmpty()) details << tr("After · %1").arg(slotsAfter.join(", "));
      if (!invoked.isEmpty()) details << invoked.join(", ");
      ruleDetails_->setText(details.join("    "));
    } else
      ruleDetails_->setText(tr("Natural Arabic shaping · %1. Teal glyph names share a source cluster "
                               "affected by this lookup.")
                                .arg(proofs_->selected()->address()));
    const auto mode = real ? proofs_->selected()->address() : tr("Compiled combination");
    status_->setText(mode + (applied ? tr(" · lookup affected this sample")
                                     : tr(" · no observed effect from this lookup")));
    if (real && std::any_of(sequence_.begin(), sequence_.end(), [](auto c) { return c == 0; }))
      status_->setText(status_->text() + tr(" · contains a missing glyph"));
    sceneRows_.clear();
    scene_->clear();
    baseRing_ = markDot_ = baseDefault_ = markDefault_ = nullptr;
    baseGuide_ = markGuide_ = nullptr;
    leftGap_ = rightGap_ = nullptr;
    const auto handlers = [this]() {
      return GestureHandlers{[this] { return beginDrag(editRole()); },
                             [this](Point delta) { dragBy(delta); }, [this] { endDrag(); }};
    };
    auto draw = [&](const PatternPreview& sample, const std::vector<GlyphParameters>& params,
                    double shift, bool interactive) {
      SceneRow row{params, shift, {}};
      QRectF bounds;
      for (std::size_t i = 0; i < sample.glyphs.size(); ++i) {
        const auto& g = sample.glyphs[i];
        auto& glyph = layout_.glyphs.at(layout_.glyphNamePerCode.at(g.code));
        QGraphicsPathItem* item = nullptr;
        const bool attached = interactive && editable_ && attachment_->currentIndex() >= 0 &&
                              i == preview_.attachments[attachment_->currentIndex()].mark;
        if (attached) {
          item = new DragItem<QGraphicsPathItem>(handlers());
          scene_->addItem(item);
          item->setData(0, "lookupMarkBody");
          item->setToolTip(tr("Drag to move this mark using the selected anchor"));
          item->setZValue(1);
        } else {
          item = scene_->addPath({});
          item->setAcceptedMouseButtons(Qt::NoButton);
          item->setToolTip(QString::fromStdString(glyph.name));
        }
        item->setPath(digitalkhatt::qt::pathForGlyph(*glyph.getAlternate(g.parameters)));
        item->setPen(Qt::NoPen);
        item->setData(1, QString::fromStdString(layout_.resolveGlyphInstance(g.code).sourceGlyph->name));
        const auto* word = real ? proofs_->selected() : nullptr;
        const bool outside =
            word && (g.cluster < unsigned(word->start) || g.cluster >= unsigned(word->endWithSpace()));
        const bool observed = real && interactive && !editable_ && proofs_->affected(g.cluster) && !outside;
        item->setBrush(attached || observed ? QColor("#007d75")
                       : outside            ? QColor("#8b8f91")
                                            : QColor("#272d33"));
        item->setPos(g.x, g.y + shift);
        row.items.push_back(item);
        bounds |= item->sceneBoundingRect();
      }
      sceneRows_.push_back(std::move(row));
      return bounds;
    };
    const auto mainBounds = draw(preview_, parameters, 0, true);
    if (previous_->isChecked() && !beforeInk_.isEmpty()) {
      auto* before = scene_->addPath(beforeInk_, QPen(QColor("#a85137"), 0, Qt::DashLine));
      before->setZValue(2);
      before->setAcceptedMouseButtons(Qt::NoButton);
    }
    reference_->clear();
    if (real) {
      int cluster = -1;
      if (target(AnchorRole::Mark)) {
        const auto& g = preview_.glyphs[preview_.attachments[attachment_->currentIndex()].mark];
        const auto* word = proofs_->selected();
        unsigned end = unsigned(word->start + word->length);
        for (const auto& next : preview_.glyphs)
          if (next.cluster > g.cluster) end = std::min(end, next.cluster);
        const auto source = word->lineText.mid(int(g.cluster), int(end - g.cluster)).remove(QChar(0x034f));
        if (std::count_if(preview_.glyphs.begin(), preview_.glyphs.end(),
                          [&](const auto& other) { return g.cluster == other.cluster; }) == 1 &&
            source.size() == 1 && source[0].isMark())
          cluster = int(g.cluster);
      }
      const auto manuscript = proofs_->manuscript(cluster);
      reference_->setText(manuscript.note);
      if (!manuscript.svg.isEmpty()) {
        auto* art = new QGraphicsSvgItem;
        auto* renderer = new QSvgRenderer(manuscript.svg, art);
        art->setSharedRenderer(renderer);
        const auto box = art->boundingRect();
        if (renderer->isValid() && !box.isEmpty()) {
          scene_->addItem(art);
          art->setData(0, "manuscriptWord");
          art->setAcceptedMouseButtons(Qt::NoButton);
          art->setTransform(QTransform::fromScale(manuscript.sizeFU.width() / box.width(),
                                                  -manuscript.sizeFU.height() / box.height()));
          art->setPos(mainBounds.right() + 350, mainBounds.center().y() + manuscript.sizeFU.height() / 2);
          reference_->setText(tr("Font on the left · %1 on the right · same scale (66 FU per PDF point)")
                                  .arg(manuscript.note));
        } else {
          delete art;
          reference_->setText(tr("Could not render the manuscript vectors."));
        }
      }
    }
    if (target(AnchorRole::Base)) {
      baseGuide_ = scene_->addLine({}, QPen(QColor("#367bb5"), 1, Qt::DashLine));
      markGuide_ = scene_->addLine({}, QPen(QColor("#bd671c"), 1, Qt::DashLine));
      auto point = [&](QColor color, int radius) {
        auto* item = scene_->addEllipse(-radius, -radius, 2 * radius, 2 * radius, QPen(color, 1.5),
                                        Qt::NoBrush);
        item->setFlag(QGraphicsItem::ItemIgnoresTransformations);
        item->setAcceptedMouseButtons(Qt::NoButton);
        item->setZValue(9);
        return item;
      };
      baseDefault_ = point(QColor("#8fa2b3"), 4);
      markDefault_ = point(QColor("#b19a87"), 3);
      baseDefault_->setToolTip(tr("Calculated base point"));
      markDefault_->setToolTip(tr("Calculated mark point"));
      baseRing_ = point(QColor("#1677c8"), 8);
      baseRing_->setToolTip(tr("Base anchor"));
      markDot_ = scene_->addEllipse({});
      markDot_->setAcceptedMouseButtons(Qt::NoButton);
      markDot_->setRect(-4, -4, 8, 8);
      markDot_->setBrush(QColor("#c96f1c"));
      markDot_->setPen(QPen(Qt::white, 1));
      markDot_->setFlag(QGraphicsItem::ItemIgnoresTransformations);
      markDot_->setZValue(10);
      markDot_->setToolTip(tr("Resolved mark anchor"));
      for (auto* item : {baseDefault_, markDefault_, baseRing_, markDot_})
        item->setVisible(guides_->isChecked());
      for (auto* item : {baseGuide_, markGuide_}) item->setVisible(guides_->isChecked());
      QPen gapPen(QColor("#427c85"), 0, Qt::DashLine);
      leftGap_ = scene_->addLine({}, gapPen);
      rightGap_ = scene_->addLine({}, gapPen);
      for (auto* guide : {leftGap_, rightGap_}) {
        guide->setZValue(4);
        guide->setAcceptedMouseButtons(Qt::NoButton);
      }
    }
    if (compare_->isChecked() && target(AnchorRole::Base)) {
      const auto& a = preview_.attachments[attachment_->currentIndex()];
      const auto index = variationRole_->currentIndex() == 0 ? a.base : a.mark;
      auto caption = [&](QString text, const QRectF& bounds) {
        auto* label = scene_->addSimpleText(text);
        label->setBrush(QColor("#55616e"));
        label->setFlag(QGraphicsItem::ItemIgnoresTransformations);
        label->setPos(bounds.left(), bounds.top() - 100);
      };
      caption(tr("Current parameters"), mainBounds);
      double bottom = mainBounds.top() - 400;
      for (double left : {-1., 4.}) {
        auto pp = parameters;
        pp[index].lefttatweel = left;
        if (!real) pp[index] = boundedWidth(layout_, sequence_.at(index), pp[index]);
        try {
          const auto sample =
              real ? proofs_->preview(pp)
                   : previewLookupPattern(layout_, lookup_, sequence_, pp, preceding_->isChecked());
          double top = 0;
          for (const auto& g : sample.glyphs)
            top = std::max(top, g.y + layout_.getGlyph(g.code, g.parameters)->height);
          const auto bounds = draw(sample, pp, bottom - top, false);
          caption(tr("Left width %1").arg(sample.glyphs.at(index).parameters.lefttatweel), bounds);
          bottom = bounds.top() - 400;
        } catch (const std::exception& e) {
          status_->setText(status_->text() +
                           tr(" · Variation unavailable: %1")
                               .arg(QString::fromUtf8(e.what()).section('\n', 0, 0)));
        }
      }
    }
    updateAnchorItems();
    updateTargetControls();
    scene_->setSceneRect(scene_->itemsBoundingRect().adjusted(-200, -300, 200, 200));
    if (fitView) {
      view_->resetTransform();
      view_->scale(1, -1);
      view_->fit();
    } else {
      view_->setTransform(oldTransform);
      view_->centerOn(oldCenter);
    }
  } catch (const std::exception& e) {
    clearPreview();
    status_->setText(tr("Cannot preview: %1").arg(QString::fromUtf8(e.what())));
    updateTargetControls();
  }
}
void LookupPatternEditor::updateScenePreview() {
  for (std::size_t rowIndex = 0; rowIndex < sceneRows_.size(); ++rowIndex) {
    auto& row = sceneRows_[rowIndex];
    auto sample = textMode() ? proofs_->preview(row.parameters)
                             : previewLookupPattern(layout_, lookup_, sequence_, row.parameters,
                                                    preceding_->isChecked());
    if (sample.glyphs.size() != row.items.size())
      throw std::runtime_error("Preview glyph count changed during dragging");
    for (std::size_t i = 0; i < sample.glyphs.size(); ++i) {
      const auto& g = sample.glyphs[i];
      row.items[i]->setPath(
          digitalkhatt::qt::pathForGlyph(*layout_.getGlyph(g.code, g.parameters)));
      row.items[i]->setPos(g.x, g.y + row.shift);
    }
    if (rowIndex == 0) preview_ = std::move(sample);
  }
  updateAnchorItems();
  updateTargetControls();
}
void LookupPatternEditor::updateAnchorItems() {
  const auto base = target(AnchorRole::Base), mark = target(AnchorRole::Mark);
  if (!base || !mark || !baseRing_) {
    source_->clear();
    gaps_->clear();
    horizontal_->clear();
    return;
  }
  const auto& a = preview_.attachments[attachment_->currentIndex()];
  const auto& b = preview_.glyphs[a.base];
  const auto& m = preview_.glyphs[a.mark];
  const auto bi = describeAnchor(layout_, *base, b.parameters),
             mi = describeAnchor(layout_, *mark, m.parameters);
  const auto bp = QPointF(b.x, b.y) + QPointF(bi.resolved.x(), bi.resolved.y());
  const auto mp = QPointF(m.x, m.y) + QPointF(mi.resolved.x(), mi.resolved.y());
  baseRing_->setPos(bp);
  markDot_->setPos(mp);
  baseDefault_->setPos(QPointF(b.x, b.y) + QPointF(bi.calculated.x(), bi.calculated.y()));
  markDefault_->setPos(QPointF(m.x, m.y) + QPointF(mi.calculated.x(), mi.calculated.y()));
  baseGuide_->setLine(QLineF(baseDefault_->pos(), bp));
  markGuide_->setLine(QLineF(markDefault_->pos(), mp));
  source_->setText(tr("Base · %1 · calculated %2 + offset %3 → %4\nMark · %5 · calculated "
                      "%6 + offset %7 → %8")
                       .arg(QString::fromStdString(bi.source), pointText(bi.calculated),
                            pointText(bi.adjustment), pointText(bi.resolved),
                            QString::fromStdString(mi.source), pointText(mi.calculated),
                            pointText(mi.adjustment), pointText(mi.resolved)));
  const auto outline = [&](const PatternGlyph& g) {
    const auto* glyph = layout_.getGlyph(g.code, g.parameters);
    return geometry::buildConvexPartsFromCubics(geometry::getGlyphCubic(glyph->mpPath()),
                                                geometry::CUBIC_FLATNESS_TOLERANCE)
        .translated(g.x, g.y);
  };
  const auto ink = outline(m);
  QStringList clearances;
  const auto measure = [&](const PatternGlyph& other) {
    const auto body = outline(other);
    if (ink.empty() || body.empty()) return;
    const auto distance = geometry::getDistance(ink, body, std::numeric_limits<double>::max());
    if (distance.polyA == size_t(-1)) return;
    const auto& c = distance.contact;
    clearances << tr("%1  %2 FU%3")
                      .arg(QString::fromStdString(layout_.glyphNamePerCode.at(other.code)))
                      .arg(c.depth_or_gap, 0, 'f', 1)
                      .arg(c.intersect ? tr(" overlap") : "");
  };
  measure(b);
  for (size_t i = a.base + 1; i < preview_.glyphs.size(); ++i) {
    const auto& other = preview_.glyphs[i];
    const auto& name = layout_.glyphNamePerCode.at(other.code);
    if (name == "space") break;
    const auto type = layout_.glyphGlobalClasses.find(other.code);
    if (i != a.mark && type != layout_.glyphGlobalClasses.end() &&
        (type->second == OtLayout::BaseGlyph || type->second == OtLayout::LigatureGlyph)) {
      measure(other);
      break;
    }
  }
  gaps_->setText(clearances.isEmpty()
                     ? QString{}
                     : tr("Shortest outline gaps from the mark · %1").arg(clearances.join("   /   ")));
  if (textMode()) {
    const auto& varied = variationRole_->currentIndex() == 0 ? b : m;
    source_->setText(source_->text() +
                     tr("\nCurrent %1 width axes · left %2, right %3")
                         .arg(QString::fromStdString(layout_.glyphNamePerCode.at(varied.code)))
                         .arg(varied.parameters.lefttatweel)
                         .arg(varied.parameters.righttatweel));
  }
  updateInkGaps();
}
void LookupPatternEditor::updateInkGaps() {
  if (!leftGap_ || !rightGap_ || sceneRows_.empty() || !target(AnchorRole::Mark)) return;
  leftGap_->hide();
  rightGap_->hide();
  std::vector<ProofInk> paths;
  const auto& items = sceneRows_.front().items;
  for (size_t i = 0; i < items.size(); ++i)
    paths.push_back({QString::fromStdString(layout_.glyphNamePerCode.at(preview_.glyphs.at(i).code)),
                     items[i]->mapToScene(items[i]->path())});
  auto result = horizontalInkGaps(paths, preview_.attachments.at(attachment_->currentIndex()).mark,
                                  slice_->currentData().toDouble());
  if (!result) {
    horizontal_->setText(tr("No mark ink at this height."));
    return;
  }
  const auto format = [&](const std::optional<InkNeighbour>& n, double edge, QGraphicsLineItem* line) {
    if (!n) return tr("open");
    line->setLine(edge, result->y, n->x, result->y);
    line->setVisible(guides_->isChecked());
    return tr("%1 FU to %2").arg(n->gap, 0, 'f', 1).arg(n->glyph);
  };
  auto label = tr("Left · %1    Right · %2")
                   .arg(format(result->leftInk, result->left, leftGap_),
                        format(result->rightInk, result->right, rightGap_));
  if (!result->overlapping.empty()) label += tr("    Overlaps · %1").arg(result->overlapping.join(", "));
  horizontal_->setText(label);
}
void LookupPatternEditor::updateTargetControls() {
  const QSignalBlocker a(offsetX_), b(offsetY_), c(markOffsetX_), d(markOffsetY_);
  const auto base = target(AnchorRole::Base), mark = target(AnchorRole::Mark);
  const auto bv = base ? anchorAdjustment(layout_, *base).value_or(Point{}) : Point{};
  const auto mv = mark ? anchorAdjustment(layout_, *mark).value_or(Point{}) : Point{};
  offsetX_->setValue(bv.x());
  offsetY_->setValue(bv.y());
  markOffsetX_->setValue(mv.x());
  markOffsetY_->setValue(mv.y());
  const auto t = target(editRole());
  proofs_->showScope(textMode() && editable_ ? t : std::nullopt);
  const bool enabled = editable_ && t.has_value() && !drag_;
  scope_->setEnabled(enabled);
  moveBar_->setEnabled(enabled);
  anchorRows_[0]->setVisible(editRole() == AnchorRole::Base);
  anchorRows_[1]->setVisible(editRole() == AnchorRole::Mark);
  for (auto* row : anchorRows_) row->setEnabled(enabled);
  owner_->setEnabled(t && t->lookup != lookup_ && !drag_);
  widthOptions_->setEnabled(bool(base) && !drag_);
  slice_->setEnabled(bool(base) && !drag_);
  guides_->setEnabled(bool(base) && !drag_);
  if (t && editable_) {
    const auto scope = t->role == AnchorRole::Base ? tr("all marks in this class on this base")
                                                   : tr("this mark on all bases in this class");
    scopeNote_->setText(tr("%1 · %2 · %3 · subtable %4. This changes %5.")
                            .arg(QString::fromStdString(t->lookup), QString::fromStdString(t->markClass),
                                 QString::fromStdString(t->glyph))
                            .arg(t->subtable + 1)
                            .arg(scope));
  } else
    scopeNote_->setText(tr("Preview only. Choose an applied mark attachment to edit."));
}
void LookupPatternEditor::applyOffset(AnchorRole role, std::optional<Point> value) {
  if (!editable_ || drag_) return;
  if (auto t = target(role)) {
    const auto before = anchorAdjustment(layout_, *t);
    if (value && !before && *value == Point{}) return;
    if (before != value) {
      rememberInk();
      undo_->push(new OffsetCommand(layout_, changes_, *t, value));
    }
  }
}
void LookupPatternEditor::rememberInk() {
  if (!target(AnchorRole::Mark) || sceneRows_.empty()) return;
  auto* mark = sceneRows_.front().items.at(preview_.attachments.at(attachment_->currentIndex()).mark);
  beforeInk_ = mark->mapToScene(mark->path());
  previous_->setEnabled(!beforeInk_.isEmpty());
}
void LookupPatternEditor::forgetInk() {
  beforeInk_ = {};
  previous_->setEnabled(false);
}
void LookupPatternEditor::nudge(Point delta) {
  const auto role = editRole();
  auto t = target(role);
  if (!editable_ || drag_ || !t) return;
  const auto& a = preview_.attachments.at(attachment_->currentIndex());
  const auto& g = preview_.glyphs.at(role == AnchorRole::Base ? a.base : a.mark);
  try {
    applyOffset(role, adjustmentForMove(layout_, *t, g.parameters,
                                        role == AnchorRole::Base ? delta : Point{} - delta));
  } catch (const std::exception& e) {
    status_->setText(QString::fromUtf8(e.what()));
  }
}
bool LookupPatternEditor::beginDrag(AnchorRole role) {
  if (!editable_ || drag_) return false;
  auto t = target(role);
  if (!t) return false;
  const auto& a = preview_.attachments[attachment_->currentIndex()];
  const auto index = role == AnchorRole::Base ? a.base : a.mark;
  static quint64 nextGesture = 1;
  drag_ = DragState{*t,
                    preview_.glyphs[index].parameters,
                    describeAnchor(layout_, *t, preview_.glyphs[index].parameters).resolved,
                    nextGesture++,
                    false};
  for (auto* widget : {rules_, caseLimit_, attachment_, variationRole_}) widget->setEnabled(false);
  for (auto* spin : {left_, right_}) spin->setEnabled(false);
  preceding_->setEnabled(false);
  compare_->setEnabled(false);
  cases_->setEnabled(false);
  tabs_->setEnabled(false);
  updateTargetControls();
  emit draggingChanged(true);
  return true;
}
void LookupPatternEditor::dragBy(Point delta) {
  if (!drag_) return;
  try {
    const auto at = describeAnchor(layout_, drag_->target, drag_->parameters).resolved;
    const auto move = drag_->target.role == AnchorRole::Base ? delta : Point{} - delta;
    if (move == Point{} && !drag_->macro) return;
    const auto value =
        adjustmentForMove(layout_, drag_->target, drag_->parameters, drag_->initialAnchor + move - at);
    if (anchorAdjustment(layout_, drag_->target) != std::optional<Point>{value}) {
      if (!drag_->macro) {
        rememberInk();
        undo_->beginMacro(drag_->target.role == AnchorRole::Base ? tr("Move mark using base anchor")
                                                                 : tr("Move mark anchor"));
        drag_->macro = true;
      }
      undo_->push(new OffsetCommand(layout_, changes_, drag_->target, value, drag_->gesture));
    }
  } catch (const std::exception& e) {
    status_->setText(QString::fromUtf8(e.what()));
  }
}
void LookupPatternEditor::endDrag() {
  if (!drag_) return;
  const bool macro = drag_->macro;
  drag_.reset();
  if (macro) undo_->endMacro();
  for (auto* widget : {rules_, caseLimit_, attachment_, variationRole_}) widget->setEnabled(true);
  for (auto* spin : {left_, right_}) spin->setEnabled(true);
  preceding_->setEnabled(true);
  compare_->setEnabled(true);
  cases_->setEnabled(true);
  tabs_->setEnabled(true);
  updateTargetControls();
  emit draggingChanged(false);
  // Defer deleting the released graphics item until its event handler returns.
  QTimer::singleShot(0, this, [this] {
    if (!drag_) renderPreview(false);
  });
}
