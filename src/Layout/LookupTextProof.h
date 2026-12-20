#pragma once

#include "LookupPatterns.h"
#include <QString>
#include <memory>
#include <set>

class OtLayout;
struct hb_font_t;

struct LookupTextResult {
  digitalkhatt::layout::PatternPreview preview;
  std::set<unsigned> affectedClusters;
};
struct ProofWidth {
  unsigned cluster, code;
  int occurrence;
  GlyphParameters delta;
};
std::string inspectorLookupReference(const OtLayout&, const std::string& parent, const std::string& name);

// A real Arabic shaping pass for the inspector. Reuse the face when scanning
// corpus lines, but rebuild it after an edit. No tracing on the layout hot path.
class LookupTextProof {
 public:
  LookupTextProof(OtLayout&, const std::string& lookup);
  LookupTextProof(const LookupTextProof&) = delete;
  LookupTextProof& operator=(const LookupTextProof&) = delete;
  ~LookupTextProof();
  void invalidate();
  LookupTextResult shape(const QString& text, const std::optional<ProofWidth>& width = {});
  const std::set<std::string>& owners() const { return owners_; }
  bool needsSubstitutionCaller() const { return nestedSubstitution_; }

 private:
  OtLayout& layout_;
  std::string lookup_;
  hb_font_t* font_ = nullptr;
  std::set<std::string> owners_;
  bool nestedSubstitution_ = false;
};
