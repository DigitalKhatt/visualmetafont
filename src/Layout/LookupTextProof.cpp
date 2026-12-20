#include "LookupTextProof.h"
#include "OtLayout.h"
#include "Lookup.h"
#include "Subtable.h"
#include "GlyphVis.h"
#include "hb-ot-layout-gpos-table.hh"
#include <charconv>
#include <exception>
#include <map>

using namespace digitalkhatt::layout;
namespace {
// HarfBuzz emits the table/lookup boundaries in release builds. Detailed
// recursion messages are optional. Compare actual effects across the selected
// pass, then retain only attachments still owned by that action at end of GPOS.
struct Position {
  unsigned code, cluster;
  GlyphParameters axes;
  int x, y, advance, chain;
  std::optional<GlyphProvenance> owner;
  bool operator==(const Position&) const = default;
};
struct Trace {
  OtLayout& layout;
  bool wantGsub;
  int index;
  bool gpos = false;
  std::vector<Position> before, atEnd;
  std::map<unsigned, Position> attachments;
  std::set<unsigned> clusters;
  std::exception_ptr error;
  const ProofWidth* width = nullptr;
  bool varied = false;

  static void vary(hb_buffer_t* b, hb_font_t*, void* data) {
    auto& t = *static_cast<Trace*>(data);
    try {
      int occurrence = 0;
      for (unsigned i = 0; i < b->len; ++i) {
        auto& g = b->info[i];
        const auto& w = *t.width;
        if (g.cluster != w.cluster || g.codepoint != w.code || occurrence++ != w.occurrence) continue;
        const auto instance = t.layout.resolveGlyphInstance(g.codepoint);
        auto axes = t.layout.glyphParameters(g);
        const auto found = t.layout.expandableGlyphs.find(instance.sourceGlyph->name);
        if (found != t.layout.expandableGlyphs.end()) {
          const auto& limit = found->second;
          axes.lefttatweel =
              std::clamp(axes.lefttatweel + w.delta.lefttatweel, limit.minLeft, limit.maxLeft);
          axes.righttatweel =
              std::clamp(axes.righttatweel + w.delta.righttatweel, limit.minRight, limit.maxRight);
          t.layout.setGlyphParameters(g, axes);
        }
        t.varied = true;
        return;
      }
    } catch (...) {
      t.error = std::current_exception();
    }
  }

  std::vector<Position> snapshot(hb_buffer_t* b) const {
    std::vector<Position> rows;
    rows.reserve(b->len);
    for (unsigned i = 0; i < b->len; ++i) {
      const auto& g = b->info[i];
      auto state = layout.glyphInstanceState(g);
      Position p{g.codepoint, g.cluster, std::move(state.parameters), 0, 0, 0, 0, {}};
      if (gpos) {
        const auto& xy = b->pos[i];
        p.x = xy.x_offset;
        p.y = xy.y_offset;
        p.advance = xy.x_advance;
        p.chain = xy.attach_chain();
        p.owner = state.positioning;
      }
      rows.push_back(std::move(p));
    }
    return rows;
  }

  void finished(hb_buffer_t* buffer) {
    auto after = snapshot(buffer);
    if (gpos) {
      if (after.size() != before.size()) throw std::runtime_error("Positioning changed the glyph count");
      for (unsigned i = 0; i < after.size(); ++i) {
        if (after[i] == before[i]) continue;
        clusters.insert(after[i].cluster);
        if (after[i].chain && after[i].owner) attachments[i] = after[i];
      }
    } else {
      // A ligature or decomposition shifts subsequent indices. Compare the
      // shaped glyphs at their original Unicode clusters.
      using Group = std::map<unsigned, std::vector<Position>>;
      Group previous, current;
      for (auto& p : before) previous[p.cluster].push_back(std::move(p));
      for (auto& p : after) current[p.cluster].push_back(std::move(p));
      for (const auto& [k, v] : current)
        if (!previous.contains(k) || previous.at(k) != v) clusters.insert(k);
      for (const auto& [k, v] : previous)
        if (!current.contains(k)) clusters.insert(k);
    }
    before.clear();
  }
  void message(hb_buffer_t* b, std::string_view msg) {
    if (msg.starts_with("start table ")) gpos = msg.starts_with("start table GPOS");
    if (!wantGsub && msg.starts_with("end table GPOS")) atEnd = snapshot(b);
    if (index < 0 || wantGsub == gpos) return;
    const bool start = msg.starts_with("start lookup ");
    if (!start && !msg.starts_with("end lookup ")) return;
    msg.remove_prefix(start ? 13 : 11);
    int n = -1;
    std::from_chars(msg.data(), msg.data() + msg.size(), n);
    if (n != index) return;
    if (start)
      before = snapshot(b);
    else
      finished(b);
  }
  static hb_bool_t callback(hb_buffer_t* b, hb_font_t*, const char* msg, void* data) {
    auto& trace = *static_cast<Trace*>(data);
    if (!trace.error) {
      try {
        trace.message(b, msg);
      } catch (...) {
        trace.error = std::current_exception();
      }
    }
    return true;
  }
};
}  // namespace

std::string inspectorLookupReference(const OtLayout& layout, const std::string& parent,
                                     const std::string& name) {
  const auto local = parent + "." + name;
  return layout.lookupsIndexByName.contains(local) ? local : name;
}
LookupTextProof::LookupTextProof(OtLayout& layout, const std::string& name)
    : layout_(layout), lookup_(name) {
  const auto visit = [&](const auto& self, const std::string& current) -> void {
    if (!owners_.insert(current).second) return;
    const auto definition = layout.lookupsIndexByName.find(current);
    if (definition == layout.lookupsIndexByName.end())
      throw std::invalid_argument("Unknown compiled lookup: " + current);
    auto* node = layout.lookups.at(definition->second);
    for (auto* table : node->subtables)
      if (auto* chain = dynamic_cast<ChainingSubtable*>(table))
        for (const auto& record : chain->compiledRule.lookupRecords)
          self(self, inspectorLookupReference(layout, current, record.lookupName));
  };
  visit(visit, name);
  auto* lookup = layout.lookups.at(layout.lookupsIndexByName.at(name));
  nestedSubstitution_ =
      lookup->isGsubLookup() &&
      std::none_of(layout.allFeatures.begin(), layout.allFeatures.end(), [&](const auto& entry) {
        return std::find(entry.second.begin(), entry.second.end(), lookup) != entry.second.end();
      });
}
LookupTextProof::~LookupTextProof() { invalidate(); }
void LookupTextProof::invalidate() {
  if (font_) hb_font_destroy(font_);
  font_ = nullptr;
}
LookupTextResult LookupTextProof::shape(const QString& text, const std::optional<ProofWidth>& width) {
  layout_.prepareLookupPreview();
  if (!font_ || hb_font_get_face(font_) != layout_.face) {
    invalidate();
    font_ = layout_.createFont(1, false, !layout_.useNormAxisValues);
  }
  auto* lookup = layout_.lookups.at(layout_.lookupsIndexByName.at(lookup_));
  const bool gsub = lookup->isGsubLookup();
  const auto& indices = gsub ? layout_.gsublookupsIndexByName : layout_.gposlookupsIndexByName;
  const auto it = indices.find(lookup_);
  Trace trace{layout_, gsub, it == indices.end() ? -1 : it->second};
  std::unique_ptr<hb_buffer_t, decltype(&hb_buffer_destroy)> buf(hb_buffer_create(), hb_buffer_destroy);
  auto* b = buf.get();
  hb_buffer_set_direction(b, HB_DIRECTION_RTL);
  hb_buffer_set_script(b, HB_SCRIPT_ARABIC);
  hb_buffer_set_language(b, hb_language_from_string("ar", -1));
  hb_buffer_set_cluster_level(b, HB_BUFFER_CLUSTER_LEVEL_MONOTONE_CHARACTERS);
  hb_buffer_add_utf16(b, text.utf16(), text.size(), 0, text.size());
  hb_buffer_set_message_func(b, Trace::callback, &trace, nullptr);
  if (width) {
    trace.width = &*width;
    hb_buffer_set_post_gsub_func(b, Trace::vary, &trace, nullptr);
  }
  const hb_feature_t color{HB_TAG('t', 'j', 'w', 'd'), 0, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END};
  hb_shape(font_, b, &color, 1);
  if (trace.error) std::rethrow_exception(trace.error);
  if (width && !trace.varied)
    throw std::runtime_error("The selected glyph could not be varied in this text");
  if (!b->successful) throw std::runtime_error("Arabic shaping did not complete");
  LookupTextResult result;
  result.affectedClusters = std::move(trace.clusters);
  auto& preview = result.preview;
  double pen = 0;
  for (unsigned i = 0; i < b->len; ++i) {
    const auto j = b->len - 1 - i;  // HarfBuzz returns visual order for RTL.
    const auto& g = b->info[j];
    const auto& pos = b->pos[j];
    pen -= pos.x_advance;
    preview.glyphs.push_back({std::uint16_t(g.codepoint), g.cluster, pen + pos.x_offset,
                              double(pos.y_offset), double(pos.x_advance), layout_.glyphParameters(g)});
  }
  // Don't infer parents by searching for a glyph name: two identical letters
  // can occur in the same word. Check the captured indices against final output.
  if (!gsub && trace.atEnd.size() == b->len) {
    for (unsigned i = 0; i < b->len; ++i) {
      const auto& p = trace.atEnd[i];
      if (!p.owner || p.owner->lookup_index >= layout_.gposlookups.size()) continue;
      const bool direct = int(p.owner->lookup_index) == trace.index;
      const auto at = trace.attachments.find(i);
      if (!direct &&
          (at == trace.attachments.end() || at->second.owner != p.owner || at->second.chain != p.chain))
        continue;
      if (p.code != preview.glyphs[i].code || p.cluster != preview.glyphs[i].cluster) continue;
      if (direct) result.affectedClusters.insert(p.cluster);
      const int parent = int(i) + p.chain;
      if (!p.chain || parent < 0 || parent >= int(b->len) ||
          trace.atEnd[parent].code != preview.glyphs[parent].code ||
          trace.atEnd[parent].cluster != preview.glyphs[parent].cluster)
        continue;
      auto* owner = layout_.gposlookups[p.owner->lookup_index];
      if (!owners_.contains(owner->name)) continue;
      if (p.owner->subtable_index >= owner->subtables.size()) continue;
      auto* sub = dynamic_cast<MarkBaseSubtable*>(owner->subtables[p.owner->subtable_index]);
      if (!sub || !sub->markCodes.contains(p.code)) continue;
      preview.attachments.push_back({std::size_t(parent), i, p.owner->subtable_index, owner->name,
                                     sub->classNamebyIndex.at(sub->markCodes.at(p.code))});
    }
  }
  preview.selectedLookupApplied = !result.affectedClusters.empty();
  return result;
}
