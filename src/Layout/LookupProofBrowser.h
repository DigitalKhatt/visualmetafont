#pragma once
#include "LookupManuscript.h"
#include "LookupTextProof.h"
#include <QWidget>
#include <QTimer>
class QLabel;
class QLineEdit;
class QListView;
class QPushButton;
class QSpinBox;
class QSortFilterProxyModel;
class QCheckBox;
class ProofWords;

struct ProofWord {
  QString lineText;
  int page, line, ordinal, start, length;
  bool hit;
  std::vector<int> anchors;
  bool missing = false;
  QString word() const { return lineText.mid(start, length); }
  QString address() const;
  int endWithSpace() const;
};

class LookupProofBrowser : public QWidget {
  Q_OBJECT
 public:
  LookupProofBrowser(OtLayout&, const QString& lookup, const QList<QString>& pages, int currentPage,
                     const QString& fontDir, const QString& corpusName);
  void activate();
  void pause();
  void invalidate();
  void setCorpus(const QList<QString>&, int page, const QString& name);
  const ProofWord* selected() const;
  void openExample(ProofWord word);
  digitalkhatt::layout::PatternPreview preview(const std::vector<GlyphParameters>& deltas = {});
  ManuscriptWord manuscript(int cluster = -1);
  void showScope(const std::optional<digitalkhatt::layout::AnchorTarget>&);
  bool affected(unsigned cluster) const { return clusters_.contains(cluster); }
  bool fullLine() const;
 signals:
  void sampleChanged();

 private:
  void scanPages(bool all);
  void inspectText(const QString& text, bool showUnmatched);
  void start(bool showUnmatched);
  void advance();
  void finish(bool stopped);
  void openCatalog();
  void showCoverage();
  LookupTextProof shaper_;
  OtLayout& layout_;
  LookupManuscript catalog_;
  std::set<unsigned> clusters_;
  QString cachedLine_;
  std::optional<LookupTextResult> natural_;
  QList<QString> pages_;
  struct Line {
    QString text;
    int page, line;
  };
  QVector<Line> lines_;
  int scanned_ = 0, errors_ = 0, missing_ = 0;
  bool started_ = false, showUnmatched_ = false;
  QString firstError_, fontDir_;
  QTimer timer_;
  ProofWords* words_;
  QSortFilterProxyModel* filter_;
  QListView* list_;
  QLabel* status_;
  QLineEdit *input_, *search_;
  QCheckBox* context_;
  QSpinBox* page_;
  QPushButton* stop_;
  QLabel* corpusLabel_;
  QPushButton *findPage_, *findAll_;
  QPushButton* shared_;
  QLabel* scopeCount_;
  std::optional<digitalkhatt::layout::AnchorTarget> scope_, filterTarget_;
  void updateScopeCount();
  QString projectKey_, savedKey_, catalogKey_;
  QPushButton *saveWord_, *recall_;
  QVector<ProofWord> saved_;
  bool savedMode_ = false;
  std::optional<ProofWord> requestedWord_;
  void saveExample();
  void openSaved();
  void updateSavedControls();
};
