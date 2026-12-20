#include "LookupProofBrowser.h"
#include <QtWidgets>
#include <QTextCodec>
#include "MushafLayout.h"
#include "OtLayout.h"
#include "Lookup.h"
#include "Subtable.h"
using digitalkhatt::layout::AnchorRole;
using digitalkhatt::layout::AnchorTarget;
using digitalkhatt::layout::PatternPreview;

QString ProofWord::address() const {
  return page ? QObject::tr("Page %1 · Line %2 · Word %3").arg(page).arg(line).arg(ordinal)
              : QObject::tr("Line %1 · Word %2").arg(line).arg(ordinal);
}
int ProofWord::endWithSpace() const {
  int end = start + length;
  while (end < lineText.size() && lineText.at(end).isSpace()) ++end;
  return end;
}
namespace {
bool sameExample(const ProofWord& a, const ProofWord& b) {
  return a.page == b.page && a.line == b.line && a.ordinal == b.ordinal && a.lineText == b.lineText;
}
}  // namespace

class ProofWords : public QAbstractListModel {
  struct ByAnchor {
    bool operator()(const AnchorTarget& a, const AnchorTarget& b) const {
      return std::tie(a.lookup, a.subtable, a.markClass, a.glyph, a.role) <
             std::tie(b.lookup, b.subtable, b.markClass, b.glyph, b.role);
    }
  };
  std::map<AnchorTarget, int, ByAnchor> ids_;
  std::vector<int> counts_;

 public:
  using QAbstractListModel::QAbstractListModel;
  QVector<ProofWord> words;
  int rowCount(const QModelIndex& parent) const override { return parent.isValid() ? 0 : words.size(); }
  QVariant data(const QModelIndex& idx, int role) const override {
    if (!idx.isValid()) return {};
    const auto& w = words.at(idx.row());
    if (role == Qt::DisplayRole)
      return w.address() + "    " + QChar(0x2067) + w.word() + QChar(0x2069) +
             (w.missing ? tr(" · missing glyph")
              : w.hit   ? QString{}
                        : tr(" · unaffected"));
    if (role == Qt::ToolTipRole) return w.lineText;
    return {};
  }
  void clear() {
    beginResetModel();
    words.clear();
    ids_.clear();
    counts_.clear();
    endResetModel();
  }
  int indexAnchor(AnchorTarget t) {
    auto [it, inserted] = ids_.try_emplace(std::move(t), int(ids_.size()));
    if (inserted) counts_.push_back(0);
    return it->second;
  }
  int anchorId(const AnchorTarget& t) const {
    const auto it = ids_.find(t);
    return it == ids_.end() ? -1 : it->second;
  }
  int wordCount(const AnchorTarget& t) const {
    const int id = anchorId(t);
    return id < 0 ? 0 : counts_.at(id);
  }
  const auto& indexedAnchors() const { return ids_; }
  void append(QVector<ProofWord> batch) {
    if (batch.isEmpty()) return;
    beginInsertRows({}, words.size(), words.size() + batch.size() - 1);
    for (auto& w : batch) {
      for (int id : w.anchors) ++counts_[id];
      words.append(std::move(w));
    }
    endInsertRows();
  }
};

class ScopeFilter final : public QSortFilterProxyModel {
 public:
  explicit ScopeFilter(ProofWords* words) : QSortFilterProxyModel(words), words_(words) {
    setSourceModel(words);
  }
  void restrictTo(const std::optional<AnchorTarget>& value) {
    anchor_ = value ? std::optional{words_->anchorId(*value)} : std::nullopt;
    invalidateFilter();
  }

 protected:
  bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
    if (!QSortFilterProxyModel::filterAcceptsRow(row, parent)) return false;
    const auto& matches = words_->words.at(row).anchors;
    return !anchor_ || std::find(matches.begin(), matches.end(), *anchor_) != matches.end();
  }

 private:
  ProofWords* words_;
  std::optional<int> anchor_;
};

LookupProofBrowser::LookupProofBrowser(OtLayout& layout, const QString& lookup, const QList<QString>& pages,
                                       int currentPage, const QString& fontDir, const QString& corpusName)
    : shaper_(layout, lookup.toStdString()), layout_(layout), pages_(pages), fontDir_(fontDir) {
  auto* pane = new QVBoxLayout(this);
  pane->setContentsMargins(0, 4, 0, 0);
  auto* pageBar = new QHBoxLayout;
  corpusLabel_ = new QLabel;
  corpusLabel_->setWordWrap(true);
  pane->addWidget(corpusLabel_);
  pageBar->addWidget(new QLabel(tr("Page")));
  page_ = new QSpinBox;
  page_->setObjectName("proofPage");
  page_->setRange(1, std::max(1, pages_.size()));
  page_->setValue(currentPage);
  pageBar->addWidget(page_);
  findPage_ = new QPushButton(tr("Find on page"));
  findAll_ = new QPushButton(tr("Scan all pages"));
  for (auto* button : {findPage_, findAll_}) {
    button->setEnabled(!pages_.isEmpty());
    pageBar->addWidget(button);
  }
  pageBar->addStretch();
  pane->addLayout(pageBar);
  auto* textBar = new QHBoxLayout;
  input_ = new QLineEdit;
  input_->setObjectName("proofText");
  input_->setPlaceholderText(tr("Paste an Arabic word or phrase"));
  auto* inspect = new QPushButton(tr("Inspect text"));
  inspect->setObjectName("inspectProofText");
  auto* file = new QPushButton(tr("Open text…"));
  file->setObjectName("openProofFile");
  file->setToolTip(tr("Scan a UTF-8 file of attested Arabic text for this lookup"));
  textBar->addWidget(input_, 1);
  textBar->addWidget(inspect);
  textBar->addWidget(file);
  pane->addLayout(textBar);
  search_ = new QLineEdit;
  search_->setClearButtonEnabled(true);
  search_->setPlaceholderText(tr("Filter results by word or address"));
  pane->addWidget(search_);
  context_ = new QCheckBox(tr("Show full line in the preview"));
  context_->setObjectName("proofFullLine");
  connect(context_, &QCheckBox::toggled, this, &LookupProofBrowser::sampleChanged);
  pane->addWidget(context_);
  auto* scopeBar = new QHBoxLayout;
  scopeCount_ = new QLabel;
  scopeCount_->setObjectName("proofScopeCount");
  scopeCount_->setWordWrap(true);
  shared_ = new QPushButton(tr("Show shared anchor"));
  shared_->setToolTip(
      tr("Filter the scanned words to the same lookup, subtable, class, glyph and anchor role."));
  shared_->setCheckable(true);
  shared_->setEnabled(false);
  scopeBar->addWidget(scopeCount_, 1);
  scopeBar->addWidget(shared_);
  pane->addLayout(scopeBar);
  words_ = new ProofWords(this);
  auto* scopeFilter = new ScopeFilter(words_);
  filter_ = scopeFilter;
  connect(shared_, &QPushButton::toggled, this, [this, scopeFilter](bool on) {
    filterTarget_ = on ? scope_ : std::nullopt;
    shared_->setText(on ? tr("Show all anchors") : tr("Show shared anchor"));
    scopeFilter->restrictTo(filterTarget_);
    if (!list_->currentIndex().isValid()) list_->setCurrentIndex(filter_->index(0, 0));
    updateScopeCount();
  });
  filter_->setFilterCaseSensitivity(Qt::CaseInsensitive);
  list_ = new QListView;
  list_->setObjectName("proofWords");
  list_->setUniformItemSizes(true);
  list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  list_->setModel(filter_);
  pane->addWidget(list_, 1);
  auto* reviewBar = new QHBoxLayout;
  saveWord_ = new QPushButton;
  saveWord_->setObjectName("saveProofExample");
  recall_ = new QPushButton;
  recall_->setObjectName("recallProofExamples");
  reviewBar->addWidget(saveWord_);
  reviewBar->addWidget(recall_);
  reviewBar->addStretch();
  pane->addLayout(reviewBar);
  projectKey_ = "lookupInspector/examples/" + fontDir_ + "/" + lookup;
  connect(saveWord_, &QPushButton::clicked, this, &LookupProofBrowser::saveExample);
  connect(recall_, &QPushButton::clicked, this, &LookupProofBrowser::openSaved);
  connect(this, &LookupProofBrowser::sampleChanged, this, &LookupProofBrowser::updateSavedControls);
  updateSavedControls();
  auto* footer = new QHBoxLayout;
  status_ = new QLabel;
  status_->setObjectName("proofScanStatus");
  status_->setWordWrap(true);
  footer->addWidget(status_, 1);
  stop_ = new QPushButton(tr("Stop scan"));
  stop_->setObjectName("stopLookupScan");
  stop_->hide();
  footer->addWidget(stop_);
  auto* catalogButton = new QPushButton(tr("Manuscript catalog…"));
  footer->addWidget(catalogButton);
  pane->addLayout(footer);
  auto* coverage = new QPushButton(tr("Attachment coverage…"));
  coverage->setObjectName("attachmentCoverage");
  reviewBar->insertWidget(2, coverage);
  connect(coverage, &QPushButton::clicked, this, &LookupProofBrowser::showCoverage);
  connect(findPage_, &QPushButton::clicked, this, [this] { scanPages(false); });
  connect(findAll_, &QPushButton::clicked, this, [this] { scanPages(true); });
  connect(inspect, &QPushButton::clicked, this, [this] { inspectText(input_->text(), true); });
  connect(input_, &QLineEdit::returnPressed, inspect, &QPushButton::click);
  connect(stop_, &QPushButton::clicked, this, [this] { finish(true); });
  connect(file, &QPushButton::clicked, this, [this] {
    const auto path = QFileDialog::getOpenFileName(this, tr("Open Arabic proof text"), {},
                                                   tr("Text files (*.txt);;All files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
      status_->setText(f.errorString());
      return;
    }
    QTextCodec::ConverterState state;
    const auto bytes = f.readAll();
    auto text = QTextCodec::codecForName("UTF-8")->toUnicode(bytes.constData(), bytes.size(), &state);
    if (f.error() || state.invalidChars || state.remainingChars) {
      status_->setText(tr("Could not read the complete file as UTF-8."));
      return;
    }
    inspectText(text, false);
  });
  connect(catalogButton, &QPushButton::clicked, this, &LookupProofBrowser::openCatalog);
  connect(search_, &QLineEdit::textChanged, this, [this](const QString& term) {
    filter_->setFilterFixedString(term);
    if (!list_->currentIndex().isValid()) list_->setCurrentIndex(filter_->index(0, 0));
    emit sampleChanged();
  });
  connect(list_->selectionModel(), &QItemSelectionModel::currentChanged, this,
          [this] { emit sampleChanged(); });
  connect(&timer_, &QTimer::timeout, this, &LookupProofBrowser::advance);
  setCorpus(pages, currentPage, corpusName);
}
void LookupProofBrowser::setCorpus(const QList<QString>& pages, int number, const QString& name) {
  pause();
  shared_->setChecked(false);
  words_->clear();
  lines_.clear();
  natural_.reset();
  catalog_.close();
  catalogKey_ = "lookupInspector/catalog/" + fontDir_ + "/" + name;
  auto reference = QSettings().value(catalogKey_).toString();
  if (reference.isEmpty() && name == "qpc_v4_layout" && !fontDir_.isEmpty())
    reference = QDir(fontDir_).absoluteFilePath("../medinamushafanalyzer/output/catalog.sqlite");
  if (!reference.isEmpty() && QFileInfo(reference).isFile()) {
    QString error;
    if (!catalog_.open(reference, error)) status_->setText(error);
  }
  savedMode_ = false;
  savedKey_ = projectKey_ + "/" + (name.isEmpty() ? "text" : name);
  saved_.clear();
  for (const auto& record : QSettings().value(savedKey_).toList()) {
    const auto m = record.toMap();
    ProofWord w{m.value("text").toString(),
                m.value("page").toInt(),
                m.value("line").toInt(),
                m.value("word").toInt(),
                m.value("start").toInt(),
                m.value("length").toInt(),
                false,
                {}};
    if (w.start >= 0 && w.length > 0 && w.start <= w.lineText.size() - w.length)
      saved_.append(std::move(w));
  }
  emit sampleChanged();
  pages_ = pages;
  page_->setRange(1, std::max(1, pages_.size()));
  page_->setValue(number);
  findPage_->setEnabled(!pages_.isEmpty());
  findAll_->setEnabled(!pages_.isEmpty());
  corpusLabel_->setText(name.isEmpty() ? tr("Arabic text · natural width")
                                       : tr("%1 · natural width").arg(name));
  started_ = false;
  if (isVisible()) activate();
}
void LookupProofBrowser::activate() {
  if (started_) return;
  if (!pages_.isEmpty())
    scanPages(false);
  else
    status_->setText(tr("Enter a word or open a text file to inspect it."));
}
void LookupProofBrowser::openCatalog() {
  const auto file = QFileDialog::getOpenFileName(this, tr("Open 1441 manuscript catalog"), fontDir_,
                                                 tr("SQLite catalog (*.sqlite *.db)"));
  if (file.isEmpty()) return;
  QString error;
  if (!catalog_.open(file, error)) {
    status_->setText(error);
    return;
  }
  QSettings().setValue(catalogKey_, file);
  emit sampleChanged();
}
void LookupProofBrowser::showCoverage() {
  using Class = std::tuple<std::string, size_t, std::string>;
  struct Usage {
    int words = 0;
    std::set<std::string> bases, marks;
  };
  std::map<Class, Usage> groups;
  for (const auto& name : shaper_.owners()) {
    const auto* lookup = layout_.lookups.at(layout_.lookupsIndexByName.at(name));
    for (size_t i = 0; i < lookup->subtables.size(); ++i)
      if (const auto* table = dynamic_cast<MarkBaseSubtable*>(lookup->subtables[i]))
        for (const auto& [cls, data] : table->classes) groups.try_emplace({name, i, cls});
  }
  std::vector<Usage*> classes(words_->indexedAnchors().size());
  for (const auto& [t, id] : words_->indexedAnchors()) {
    auto& group = groups[{t.lookup, t.subtable, t.markClass}];
    classes.at(id) = &group;
    (t.role == AnchorRole::Base ? group.bases : group.marks).insert(t.glyph);
  }
  for (const auto& w : words_->words) {
    std::set<Usage*> used;
    for (int id : w.anchors) used.insert(classes.at(id));
    for (auto* group : used) ++group->words;
  }
  auto* dialog = new QDialog(this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("Attachment coverage"));
  dialog->resize(760, 410);
  auto* box = new QVBoxLayout(dialog);
  auto* note = new QLabel(tr("%1. Counts refer to final attachments in the scanned text. A zero identifies "
                             "a class that still needs an example.")
                              .arg(status_->text()));
  note->setWordWrap(true);
  box->addWidget(note);
  auto* table = new QTreeWidget;
  table->setObjectName("coverageRows");
  table->setRootIsDecorated(false);
  table->setAlternatingRowColors(true);
  table->setHeaderLabels(
      {tr("Owning lookup"), tr("Subtable"), tr("Class"), tr("Words"), tr("Bases"), tr("Marks")});
  for (const auto& [key, usage] : groups) {
    const auto& [lookup, sub, cls] = key;
    new QTreeWidgetItem(table, {QString::fromStdString(lookup), QString::number(sub + 1),
                                QString::fromStdString(cls), QString::number(usage.words),
                                QString::number(usage.bases.size()), QString::number(usage.marks.size())});
  }
  table->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  box->addWidget(table);
  if (groups.empty()) box->addWidget(new QLabel(tr("This lookup has no mark attachment classes.")));
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
  box->addWidget(buttons);
  dialog->show();
}
void LookupProofBrowser::scanPages(bool all) {
  savedMode_ = false;
  lines_.clear();
  for (int p = all ? 1 : page_->value(); p <= (all ? pages_.size() : page_->value()); ++p) {
    int line = 0;
    for (const auto& t : digitalkhatt::splitMushafLines(pages_.at(p - 1).toStdU16String()))
      lines_.append({QString::fromStdU16String(t), p, ++line});
  }
  start(false);
}
void LookupProofBrowser::inspectText(const QString& text, bool showUnmatched) {
  savedMode_ = false;
  lines_.clear();
  int line = 0;
  for (const auto& t : text.split('\n')) {
    ++line;
    if (!t.trimmed().isEmpty()) lines_.append({t, 0, line});
  }
  start(showUnmatched);
}
void LookupProofBrowser::updateSavedControls() {
  const auto* w = selected();
  const bool present = w && std::any_of(saved_.begin(), saved_.end(),
                                        [&](const auto& other) { return sameExample(*w, other); });
  saveWord_->setEnabled(w != nullptr);
  saveWord_->setText(present ? tr("Remove saved example") : tr("Save example"));
  recall_->setText(tr("Saved examples (%1)").arg(saved_.size()));
  recall_->setEnabled(!saved_.isEmpty());
}
void LookupProofBrowser::saveExample() {
  const auto* w = selected();
  if (!w) return;
  auto found =
      std::find_if(saved_.begin(), saved_.end(), [&](const auto& other) { return sameExample(*w, other); });
  if (found != saved_.end())
    saved_.erase(found);
  else
    saved_.append(*w);
  QVariantList records;
  for (const auto& s : saved_)
    records.append(QVariantMap{{"text", s.lineText},
                               {"page", s.page},
                               {"line", s.line},
                               {"word", s.ordinal},
                               {"start", s.start},
                               {"length", s.length}});
  QSettings().setValue(savedKey_, records);
  if (savedMode_)
    openSaved();
  else
    updateSavedControls();
}
void LookupProofBrowser::openSaved() {
  savedMode_ = true;
  lines_.clear();
  for (const auto& w : saved_) {
    const auto sameLine = [&](const auto& l) {
      return l.page == w.page && l.line == w.line && l.text == w.lineText;
    };
    if (std::none_of(lines_.begin(), lines_.end(), sameLine)) lines_.append({w.lineText, w.page, w.line});
  }
  start(true);
}
void LookupProofBrowser::start(bool showUnmatched) {
  timer_.stop();
  requestedWord_.reset();
  started_ = true;
  showUnmatched_ = showUnmatched;
  scanned_ = errors_ = missing_ = 0;
  firstError_.clear();
  shared_->setChecked(false);
  words_->clear();
  emit sampleChanged();
  stop_->show();
  timer_.start(0);
}
void LookupProofBrowser::advance() {
  QElapsedTimer elapsed;
  elapsed.start();
  QVector<ProofWord> batch;
  while (scanned_ < lines_.size() && elapsed.elapsed() < 12) {
    const auto& line = lines_.at(scanned_++);
    try {
      const auto proof = shaper_.shape(line.text);
      std::set<unsigned> missing;
      for (const auto& g : proof.preview.glyphs)
        if (g.code == 0) missing.insert(g.cluster);
      int ordinal = 0;
      for (int at = 0; at < line.text.size();) {
        if (line.text[at].isSpace()) {
          ++at;
          continue;
        }
        const int start = at;
        while (at < line.text.size() && !line.text[at].isSpace()) ++at;
        ++ordinal;
        const auto first = proof.affectedClusters.lower_bound(start);
        ProofWord w{line.text, line.page, line.line, ordinal, start, at - start, false, {}};
        // Attribute a changed interword space to the preceding logical word.
        const bool hit = first != proof.affectedClusters.end() && *first < unsigned(w.endWithSpace());
        const auto missingGlyph = missing.lower_bound(start);
        w.missing = missingGlyph != missing.end() && *missingGlyph < unsigned(at);
        if (!hit && !showUnmatched_ && !w.missing) continue;
        w.hit = hit;
        if (savedMode_ &&
            std::none_of(saved_.begin(), saved_.end(), [&](const auto& s) { return sameExample(s, w); }))
          continue;
        if (w.missing) ++missing_;
        for (const auto& a : proof.preview.attachments) {
          const auto& m = proof.preview.glyphs[a.mark];
          if (m.cluster < unsigned(start) || m.cluster >= unsigned(at)) continue;
          for (auto role : {AnchorRole::Base, AnchorRole::Mark}) {
            const auto& g = proof.preview.glyphs[role == AnchorRole::Base ? a.base : a.mark];
            const auto id = words_->indexAnchor(
                {a.lookup, a.markClass, layout_.glyphNamePerCode.at(g.code), a.subtable, role});
            if (std::find(w.anchors.begin(), w.anchors.end(), id) == w.anchors.end())
              w.anchors.push_back(id);
          }
        }
        batch.append(std::move(w));
      }
    } catch (const std::exception& e) {
      if (!errors_++) firstError_ = QString::fromUtf8(e.what());
    }
  }
  words_->append(std::move(batch));
  if (requestedWord_) {
    for (int i = 0; i < words_->words.size(); ++i) {
      if (!sameExample(words_->words.at(i), *requestedWord_)) continue;
      list_->setCurrentIndex(filter_->mapFromSource(words_->index(i, 0)));
      requestedWord_.reset();
      break;
    }
  }
  updateScopeCount();
  if (!list_->currentIndex().isValid() && filter_->rowCount()) list_->setCurrentIndex(filter_->index(0, 0));
  if (scanned_ == lines_.size())
    finish(false);
  else
    status_->setText(
        tr("%1 of %2 lines scanned · %3 words").arg(scanned_).arg(lines_.size()).arg(words_->words.size()));
}
void LookupProofBrowser::showScope(const std::optional<AnchorTarget>& target) {
  if (scope_ == target) return;
  scope_ = target;
  updateScopeCount();
}
void LookupProofBrowser::updateScopeCount() {
  const auto& selected = filterTarget_ ? filterTarget_ : scope_;
  shared_->setEnabled(bool(selected));
  if (!selected) {
    scopeCount_->clear();
    return;
  }
  const auto count = words_->wordCount(*selected);
  scopeCount_->setText(tr("Scanned words sharing the %1 anchor on %2 · %3")
                           .arg(selected->role == AnchorRole::Base ? tr("base") : tr("mark"),
                                QString::fromStdString(selected->glyph))
                           .arg(count));
}
void LookupProofBrowser::finish(bool stopped) {
  timer_.stop();
  stop_->hide();
  const auto count = words_->words.size();
  auto msg = (count == 1 ? tr("1 word") : tr("%1 words").arg(count)) +
             tr(" · %1 of %2 lines scanned").arg(scanned_).arg(lines_.size());
  if (stopped)
    msg += tr(" · scan stopped");
  else if (words_->words.isEmpty() && !errors_)
    msg += tr(" · no observed lookup effect");
  if (errors_) msg += tr(" · %1 shaping errors · %2").arg(errors_).arg(firstError_);
  if (shaper_.needsSubstitutionCaller())
    msg += tr(" · Use Related lookups → Called by to trace this nested substitution in text.");
  if (missing_) msg += tr(" · words with missing glyphs: %1").arg(missing_);
  status_->setText(msg);
  updateScopeCount();
}
void LookupProofBrowser::pause() {
  if (timer_.isActive()) finish(true);
}
void LookupProofBrowser::invalidate() {
  shaper_.invalidate();
  natural_.reset();
  if (timer_.isActive()) finish(true);
  if (started_ && !words_->words.isEmpty())
    status_->setText(tr("The selected word is live. Rescan to update the list after an edit."));
}
const ProofWord* LookupProofBrowser::selected() const {
  const auto idx = filter_->mapToSource(list_->currentIndex());
  return idx.isValid() ? &words_->words.at(idx.row()) : nullptr;
}
void LookupProofBrowser::openExample(ProofWord word) {
  savedMode_ = false;
  search_->clear();
  lines_ = {{word.lineText, word.page, word.line}};
  if (word.page > 0) page_->setValue(word.page);
  start(true);
  requestedWord_ = std::move(word);
}
bool LookupProofBrowser::fullLine() const { return context_->isChecked(); }
PatternPreview LookupProofBrowser::preview(const std::vector<GlyphParameters>& deltas) {
  const auto* w = selected();
  if (!w) return {};
  std::optional<ProofWidth> width;
  for (size_t i = 0; i < deltas.size(); ++i) {
    if (deltas[i].isDefault()) continue;
    const auto natural = preview();
    const auto& g = natural.glyphs.at(i);
    int occurrence = 0;
    for (size_t j = 0; j < i; ++j)
      if (natural.glyphs[j].cluster == g.cluster && natural.glyphs[j].code == g.code) ++occurrence;
    width = ProofWidth{g.cluster, g.code, occurrence, deltas[i]};
    break;
  }
  if (!natural_ || cachedLine_ != w->lineText) {
    natural_ = shaper_.shape(w->lineText);
    cachedLine_ = w->lineText;
  }
  auto varied = width ? std::optional{shaper_.shape(w->lineText, width)} : std::nullopt;
  const auto& full = varied ? *varied : *natural_;
  PatternPreview crop;
  const auto inside = [&](unsigned c) {
    return c >= unsigned(w->start) && c < unsigned(w->start + w->length);
  };
  const auto throughSpace = [&](unsigned c) {
    return c >= unsigned(w->start) && c < unsigned(w->endWithSpace());
  };
  const auto& all = full.preview;
  int first = int(all.glyphs.size()), last = -1;
  for (int i = 0; i < int(all.glyphs.size()); ++i)
    if (fullLine() || inside(all.glyphs[i].cluster) ||
        (throughSpace(all.glyphs[i].cluster) && full.affectedClusters.contains(all.glyphs[i].cluster))) {
      first = std::min(first, i);
      last = std::max(last, i);
    }
  for (const auto& a : all.attachments)
    if (inside(all.glyphs[a.mark].cluster)) {
      first = std::min(first, int(a.base));
      last = std::max(last, int(a.base));
      crop.attachments.push_back(a);
    }
  if (last < first) return crop;
  crop.glyphs.assign(all.glyphs.begin() + first, all.glyphs.begin() + last + 1);
  for (auto& a : crop.attachments) {
    a.base -= first;
    a.mark -= first;
  }
  crop.selectedLookupApplied =
      std::any_of(full.affectedClusters.begin(), full.affectedClusters.end(), throughSpace);
  clusters_ = full.affectedClusters;
  return crop;
}
ManuscriptWord LookupProofBrowser::manuscript(int cluster) {
  const auto* w = selected();
  if (fullLine()) return {{}, {}, tr("Full line · switch to the word preview for manuscript comparison")};
  if (!w || !w->page) return {{}, {}, tr("Supplied text · no manuscript address")};
  return catalog_.word(w->page, w->line, w->ordinal, w->word(), cluster < 0 ? -1 : cluster - w->start);
}
