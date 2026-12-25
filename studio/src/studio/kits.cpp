#include "studio/kits.h"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "project/session.h"

namespace ion {
namespace {
using nlohmann::json;
using Drums = DrumEngine;
static_assert(Drums::kPads == kDrumPieces.size());
void check(bool valid, const char* reason) {
  if (!valid) throw std::invalid_argument(reason);
}
bool validPad(int pad) {
  return pad >= 0 && pad < Drums::kPads;
}
}  // namespace

std::string kitModeKey(KitLoad mode) {
  switch (mode) {
    case KitLoad::Kit:
      return "kit";
    case KitLoad::Sounds:
      return "sounds";
    case KitLoad::Fill:
      return "fill";
    case KitLoad::One:
      return "one";
  }
  throw std::invalid_argument("Invalid kit mode");
}
KitLoad kitMode(std::string_view mode) {
  for (auto k : {KitLoad::Kit, KitLoad::Sounds, KitLoad::Fill})
    if (kitModeKey(k) == mode) return k;
  throw std::invalid_argument("Choose kit, sounds or fill");
}
int KitPlan::trigger(int pad) const {
  check(validPad(pad), "Invalid drum pad");
  return static_cast<int>(std::lround(controls[Drums::param(pad, Drums::kNote)]));
}

KitPlan planKit(const Session& s, int track, const KitSelection& sel) {
  check(track >= 0 && track < kTrackCount, "Choose a drum track");
  check(sel.kit >= 0 && sel.kit < static_cast<int>(kDrumKits.size()), "Unknown kit");
  check(validPad(sel.piece) && validPad(sel.pad), "Choose pad 1–16");
  check(!sel.resetKeys || sel.mode == KitLoad::Kit, "Only a full kit can reset pad keys");
  kitModeKey(sel.mode);
  const auto& old = s.track(track);
  auto table = Drums::paramTable();
  KitPlan layout{};
  layout.track = track;
  layout.newDevice = old.engine != EngineType::Drum;
  for (int pad = 0; pad < Drums::kPads; ++pad) {
    const bool present = !layout.newDevice && !old.pads[pad].sample.empty();
    const bool assign = sel.mode == KitLoad::One ? sel.pad == pad : sel.mode != KitLoad::Fill || !present;
    layout.load[pad] = assign;
    const int piece = sel.mode == KitLoad::One ? sel.piece : pad;
    if (present) {
      layout.files[pad] = old.pads[pad].sample;
      if (s.padStatus(track, pad) == Session::PadStatus::Ready) layout.ready[pad] = s.padSample(track, pad);
    }
    if (assign) {
      auto path = drumReference({sel.kit, piece});
      if (path != layout.files[pad]) layout.ready[pad].reset();
      layout.files[pad] = std::move(path);
      ++layout.assigned;
      layout.replacing += present;
    }
    const bool reset = assign && (layout.newDevice || sel.mode == KitLoad::Kit || sel.mode == KitLoad::Fill);
    for (int ctrl = 0; ctrl < Drums::kPadParamCount; ++ctrl) {
      const int i = Drums::param(pad, ctrl);
      float value = layout.newDevice ? table[i].def : s.param(engineParamRef(track, i));
      if (reset && (ctrl != Drums::kNote || sel.resetKeys || layout.newDevice)) {
        value = table[i].def;
        if (ctrl == Drums::kPan) value = kDrumPieces[piece].pan;
        if (ctrl == Drums::kChoke) value = hatGroup(piece) ? 1.f : 0.f;
      }
      layout.controls[i] = value;
    }
  }
  return layout;
}

void Session::applyKit(int t, const KitSelection& sel) {
  auto plan = planKit(*this, t, sel);
  if (!plan.assigned) return;
  auto label = std::string(kDrumKits[sel.kit].name);
  if (sel.mode == KitLoad::One) label = drumName({sel.kit, sel.piece});
  editLabel("Track " + std::to_string(t + 1) + " · " + label);
  if (plan.newDevice) setEngine(t, EngineType::Drum);
  auto& strip = tracks_[static_cast<size_t>(t)];
  for (int i = 0; i < Drums::kParamCount; ++i) setIfDifferent(engineParamRef(t, i), plan.controls[i]);
  for (int i = 0; i < Drums::kPads; ++i) {
    if (plan.files[i] != strip.pads[i].sample) setPadSample(t, i, plan.files[i]);
  }
  auto name = plan.assigned == Drums::kPads ? label : std::string{};
  if (strip.kit != name) {
    strip.kit = std::move(name);
    markDirty();
  }
}

std::unique_ptr<SoundPreview> previewKit(const KitPlan& plan, int pad, int velocity) {
  check(pad == -1 || validPad(pad), "Invalid pad");
  check(velocity >= 1 && velocity <= 127, "Velocity must be 1–127");
  auto sound = std::make_unique<SoundPreview>();
  sound->track = plan.track;
  sound->synth = std::make_unique<Drums>();
  for (int i = 0; i < Drums::kParamCount; ++i) sound->synth->setParam(i, plan.controls[i]);
  for (int i = 0; i < Drums::kPads; ++i) {
    auto key = builtinDrum(plan.files[i]);
    auto& sample = sound->samples[i];
    sample = key && plan.load[i] ? drumSample(*key) : plan.ready[i];
    if (sample) sound->synth->setSample(i, sample.get());
  }
  if (validPad(pad)) sound->strike[plan.trigger(pad)] = static_cast<uint8_t>(velocity);
  return sound;
}

json kitCatalog(std::string_view id) {
  json result = {{"count", kDrumKits.size()}, {"engine", "drum"},
                 {"rate", kSampleRate},       {"first_note", Drums::kFirstNote},
                 {"pad_count", Drums::kPads}, {"modes", {"kit", "sounds", "fill"}},
                 {"kits", json::array()}};
  auto& list = result["kits"];
  int selected = id.empty() ? -1 : kitIndex(id);
  for (int kit = 0; kit < static_cast<int>(kDrumKits.size()); ++kit) {
    const auto& spec = kDrumKits[kit];
    if (selected >= 0 && selected != kit) continue;
    json item = {{"id", spec.id}, {"name", spec.name}, {"description", spec.description}};
    if (selected >= 0) {
      auto pads = json::array();
      for (int i = 0; i < Drums::kPads; ++i) {
        DrumKey key{kit, i};
        auto seconds = std::round(drumSeconds(key) * kSampleRate) / kSampleRate;
        pads.push_back({{"pad", i + 1},
                        {"drum", drumId(key)},
                        {"name", drumName(key)},
                        {"seconds", seconds},
                        {"note", Drums::kFirstNote + i},
                        {"choke", hatGroup(i) ? 1 : 0},
                        {"pan", kDrumPieces[i].pan}});
      }
      item["pads"] = std::move(pads);
    }
    list.push_back(std::move(item));
  }
  return result;
}
}  // namespace ion
