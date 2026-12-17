#include "GlyphVis.h"
#include "Lookup.h"
#include "LookupPatterns.h"
#include "OtLayout.h"
#include "positioninganchors.hpp"
#include "font.hpp"
#include "glyph.hpp"

#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QUndoCommand>
#include <array>
#include <functional>
#include <stdexcept>

using namespace digitalkhatt::layout;

namespace {
QPoint point(Point p) { return {p.x(), p.y()}; }
QString text(Point p) { return QString("(%1, %2)").arg(p.x()).arg(p.y()); }
using Offset = std::optional<Point>;
Offset normalized(Offset value) { return value && !value->isNull() ? value : std::nullopt; }

// Qt's JSON object and the engine's ParameterJsonObject both sort their keys.
// Use Glaze's insertion-ordered objects at the editor's file boundary.
using Json = glz::generic_u64;
using Object = Json::object_t;
struct ReadOptions : glz::opts {
  bool validate_trailing_whitespace = true;
};

struct ParameterFile {
  QString path;
  Object root;
  bool crlf = false;

  explicit ParameterFile(const QString& path) : path(path) {
    QFile file(path);
    if (!file.exists()) return;
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error(file.errorString().toStdString());
    const auto bytes = file.readAll();
    if (file.error()) throw std::runtime_error(file.errorString().toStdString());
    crlf = bytes.contains("\r\n");
    if (glz::read<ReadOptions{}>(root, bytes.toStdString()))
      throw std::runtime_error("Invalid parameters.json");
  }

  void save() const {
    std::string buffer;
    if (glz::write<ParameterJsonWriteOptions{glz::opts{.prettify = true}}>(root, buffer))
      throw std::runtime_error("Cannot serialize parameters.json");
    auto bytes = QByteArray::fromStdString(buffer);
    bytes.append('\n');
    if (crlf) bytes.replace("\n", "\r\n");
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit())
      throw std::runtime_error(output.errorString().toStdString());
  }
};

// A full layout save supplies the complete set of values in sorted order.
// Update surviving members in place, then append new ones at each level.
void syncValues(Object& disk, Object& values) {
  for (auto it = disk.begin(); it != disk.end();) {
    auto found = values.find(it->first);
    if (found == values.end()) {
      it = disk.erase(it);
      continue;
    }
    if (it->second.is_object() && found->second.is_object())
      syncValues(it->second.get_object(), found->second.get_object());
    else
      it->second = std::move(found->second);
    ++it;
  }
  for (auto& [key, value] : values) disk.try_emplace(key, std::move(value));
}

using KeyPath = std::array<std::string, 5>;
using ParentPath = std::array<Object*, std::tuple_size_v<KeyPath>>;

// When reset prunes empty groups, only the outermost removed key can
// have siblings. Remember its successor so undo restores the same order.
struct RemovedKey {
  size_t depth = 0;
  std::string successor;

  void restoreOrder(const KeyPath& keys, const ParentPath& parents) const {
    if (successor.empty()) return;
    auto& parent = *parents[depth];
    if (!parent.contains(successor)) return;
    const auto& name = keys[depth];
    Object restored;
    for (auto& [key, value] : parent) {
      if (key == successor) restored.emplace(name, std::move(parent.at(name)));
      if (key != name) restored.emplace(key, std::move(value));
    }
    parent = std::move(restored);
  }
};

void saveOffset(const QString& path, const KeyPath& keys, Offset before, Offset after, RemovedKey& removed) {
  ParameterFile file(path);
  ParentPath parents{&file.root};
  for (size_t i = 0; i + 1 < keys.size(); ++i) {
    auto& node = parents[i]->try_emplace(keys[i], Object{}).first->second;
    if (!node.is_object()) throw std::runtime_error("Invalid adjustment group");
    parents[i + 1] = &node.get_object();
  }
  auto& values = *parents.back();
  const auto old = values.find(keys.back());
  const auto expected = before.value_or(Point{});
  std::array<int, 2> actual{};
  const bool matches = old == values.end()
      ? !before
      : old->second.is_array() && old->second.size() == actual.size() &&
            !glz::read_json(actual, old->second) && actual == std::array{expected.x(), expected.y()};
  if (!matches)
    throw std::runtime_error("This adjustment changed on disk. Reload positioning before editing.");

  if (after) {
    values[keys.back()] = Json::array_t{after->x(), after->y()};
    removed.restoreOrder(keys, parents);
  } else {
    for (size_t i = keys.size(); i-- > 0;) {
      auto& parent = *parents[i];
      auto next = parent.erase(parent.find(keys[i]));
      removed = {i, next == parent.end() ? std::string{} : next->first};
      if (!parent.empty()) break;
    }
  }
  file.save();
}

class AdjustmentCommand final : public QUndoCommand {
 public:
  AdjustmentCommand(const QString& name, std::function<bool(bool)> apply)
      : QUndoCommand(QObject::tr("Adjust %1").arg(name)), apply_(std::move(apply)) {}
  void undo() override { if (!apply_(false)) setObsolete(true); }
  void redo() override { if (!apply_(true)) setObsolete(true); }
 private:
  std::function<bool(bool)> apply_;
};
}  // namespace

void PositioningAnchors::saveLayout(const QString& path, const OtLayout& layout) {
  ParameterFile file(path);
  ParameterJsonObject parameters;
  layout.saveParameters(parameters);
  std::string buffer;
  Object values;
  if (glz::write_json(parameters, buffer) || glz::read_json(values, buffer))
    throw std::runtime_error("Cannot serialize positioning parameters");
  syncValues(file.root, values);
  file.save();
}

struct PositioningAnchors::Preview {
  std::unique_ptr<MPFont> drawing;
  OtLayout layout;
  QHash<QString, QString> sources;
  struct Row {
    AnchorTarget target;
    QString subtable;
  };
  QHash<QString, QMap<QString, Row>> rows;

  explicit Preview(Font* font) : drawing(font->positioningFont()), layout(drawing.get(), true, true) {
    layout.useNormAxisValues = false;
    layout.loadLookupFile("features.fea");
    for (auto* glyph : font->glyphs) sources.insert(glyph->name(), glyph->source());
    // Use the same expanded glyph classes and subtable identities as the lookup editor.
    for (const auto* lookup : layout.lookups) {
      if (lookup->type != Lookup::mark2base && lookup->type != Lookup::mark2mark) continue;
      for (const auto& p : lookupPatterns(layout, lookup->name)) {
        if (p.markClass.empty() || p.glyphSets.size() != 2) continue;
        for (int side = 0; side < 2; ++side) {
          auto key = QString("anchor:gpos:%1:%2:%3:%4").arg(QString::fromStdString(p.lookup))
                         .arg(p.subtableIndex).arg(QString::fromStdString(p.markClass)).arg(side);
          for (const auto code : p.glyphSets[side]) {
            const auto& name = layout.glyphNamePerCode.at(code);
            const auto glyph = QString::fromStdString(name);
            if (!sources.contains(glyph)) continue;
            rows[glyph].insert(key, {{p.lookup, p.markClass, name, p.subtableIndex,
                                     side ? AnchorRole::Mark : AnchorRole::Base},
                                    QString::fromStdString(p.subtable)});
          }
        }
      }
    }
  }

  GlyphParameters coordinates(Glyph* glyph) {
    GlyphParameters params;
    for (const auto& axis : glyph->font->project.internalParameters()) {
      const auto id = layout.axisRegistry.findMetaPostIndex(axis.metaPostIndex);
      if (id != digitalkhatt::NoGlyphAxis) params.set(id, axis.metaPostValue(glyph->axis(axis.key)));
    }
    return params;
  }
};

PositioningAnchors::PositioningAnchors(Font* font) : QObject(font), font_(font) {
  connect(font, &Font::projectRelocated, this, &PositioningAnchors::reload);
  connect(font, &Font::sourcesSaved, this, &PositioningAnchors::reload);
}
PositioningAnchors::~PositioningAnchors() = default;
PositioningAnchors* PositioningAnchors::forFont(Font* font) {
  auto* result = font->findChild<PositioningAnchors*>(QString(), Qt::FindDirectChildrenOnly);
  return result ? result : new PositioningAnchors(font);
}
void PositioningAnchors::watchLayout(QObject* owner, OtLayout* layout) {
  layouts_.insert(owner, layout);
  connect(owner, &QObject::destroyed, this, [this, owner] { layouts_.remove(owner); });
}
void PositioningAnchors::reload() {
  preview_.reset();
  emit reloaded();
}

PositioningAnchors::Preview& PositioningAnchors::preview(Glyph* glyph) {
  if (!preview_) {
    if (!QFileInfo::exists(QDir(font_->currentDir()).filePath("features.fea")))
      throw std::runtime_error("This project has no features.fea file.");
    preview_ = std::make_unique<Preview>(font_);
  }
  auto& p = *preview_;
  const auto name = glyph->name();
  if (p.rows.contains(name) && p.sources.value(name) != glyph->source()) {
    // A source edit changes the neutral reference. Axis changes alone reuse it.
    // Update both the neutral picture and the MetaPost macro that generates alternates.
    font_->definePositioningGlyph(*p.drawing, glyph);
    auto edge = p.drawing->renderedGlyph(int(p.drawing->numericVariable(name.toStdString())));
    if (!edge) throw std::runtime_error("The glyph did not produce a neutral drawing.");
    auto& body = p.layout.glyphs.at(name.toStdString());
    GlyphVis updated(&p.layout, edge);
    updated.charcode = body.charcode;
    p.layout.clearAlternates();
    body = std::move(updated);
    p.sources.insert(name, glyph->source());
  }
  return p;
}

QStringList PositioningAnchors::lookups(Glyph* glyph) {
  QStringList result;
  for (const auto& row : preview(glyph).rows[glyph->name()]) {
    const auto name = QString::fromStdString(row.target.lookup);
    if (!result.contains(name)) result.append(name);
  }
  return result;
}

QVector<PositioningAnchors::Anchor> PositioningAnchors::anchors(Glyph* glyph, const QString& lookup) {
  auto& p = preview(glyph);
  const auto params = p.coordinates(glyph);
  QVector<Anchor> result;
  const auto& rows = p.rows[glyph->name()];
  for (auto i = rows.cbegin(); i != rows.cend(); ++i) {
    const auto& t = i->target;
    if (QString::fromStdString(t.lookup) != lookup) continue;
    const auto info = describeAnchor(p.layout, t, params);
    const auto role = t.role == AnchorRole::Mark ? tr("Mark") : tr("Base");
    auto name = QString::fromStdString(t.markClass);
    if (name != i->subtable) name += " · " + i->subtable;
    if (t.role == AnchorRole::Mark) name += " · " + role;
    auto detail = tr("%1 / %2 / %3\n%4 · %5\nCalculated %6  Offset %7  Result %8\nDrag to save in parameters.json")
        .arg(lookup, i->subtable, QString::fromStdString(t.markClass), role, QString::fromStdString(info.source),
             text(info.calculated), text(info.adjustment), text(info.resolved));
    result.append({i.key(), name, detail, point(info.calculated), point(info.resolved), point(info.adjustment)});
  }
  return result;
}

void PositioningAnchors::adjust(Glyph* glyph, const QString& key, QPoint movement, bool reset) {
  try {
    auto& p = preview(glyph);
    const auto row = p.rows.value(glyph->name()).value(key);
    const auto& target = row.target;
    const auto before = normalized(anchorAdjustment(p.layout, target));
    const auto after = reset ? Offset{} : normalized(adjustmentForMove(
        p.layout, target, p.coordinates(glyph), Point{movement.x(),movement.y()}));
    if (before == after) return;
    const KeyPath keys{target.lookup, row.subtable.toStdString(), target.markClass,
                       target.role == AnchorRole::Base ? "baseparameters" : "markparameters", target.glyph};
    auto apply = [this, glyph, key, keys, before, after, removed = RemovedKey{}](bool redo) mutable {
      try {
        auto& model = preview(glyph);
        const auto row = model.rows.value(glyph->name()).value(key);
        if (row.subtable.toStdString() != keys[1] || glyph->name().toStdString() != keys.back())
          throw std::runtime_error("The anchor target changed.");
        const auto from = redo ? before : after, to = redo ? after : before;
        for (auto* layout : layouts_)
          if (normalized(anchorAdjustment(*layout, row.target)) != from)
            throw std::runtime_error("This anchor has unsaved positioning edits. Save them first.");
        saveOffset(QDir(font_->currentDir()).filePath("parameters.json"), keys, from, to, removed);
        setAnchorAdjustment(model.layout, row.target, to);
        for (auto* layout : layouts_) setAnchorAdjustment(*layout, row.target, to);
        emit saved(glyph->name());
        return true;
      } catch (const std::exception& e) {
        emit error(QString::fromUtf8(e.what()));
        return false;
      }
    };
    glyph->undoStack()->push(new AdjustmentCommand(QString::fromStdString(keys[2]), std::move(apply)));
  } catch (const std::exception& e) {
    emit error(QString::fromUtf8(e.what()));
  }
}
