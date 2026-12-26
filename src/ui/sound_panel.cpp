#include "ui/sound_panel.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <ftxui/dom/canvas.hpp>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "engine/drum/drum_engine.h"
#include "library/drum_sounds.h"
#include "library/fm_library.h"
#include "project/document.h"
#include "studio/chord_play.h"
#include "studio/kits.h"
#include "ui/instruments.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
Event key(char ch) {
  return Event::Character(ch);
}
constexpr auto samplers = std::array{EngineType::Sampler, EngineType::Drum};
constexpr auto types = std::array{EngineType::None, EngineType::Plaits, EngineType::Fm, EngineType::Chip,
                                  EngineType::Acid, EngineType::Sampler, EngineType::Drum};

auto starFile(const Context& c) {
  return c.session.paths().dataDir / "sound-stars.json";
}
std::set<std::string> readStars(const Context& c) {
  std::string doc;
  if (!readFile(starFile(c), doc)) return {};
  auto parsed = parseDocument(doc);
  if (!parsed.is_array() || parsed.size() > 8192) throw std::invalid_argument("Could not read sound stars");
  return parsed.get<std::set<std::string>>();
}
}  // namespace
const SoundPanel::Row* SoundPanel::selection() const {
  if (selected_ < 0 || selected_ >= static_cast<int>(visible_.size())) return nullptr;
  return &visible_[selected_];
}
const SynthSound* SoundPanel::sound() const {
  const auto* row = selection();
  if (!row || row->kind != Row::Kind::Voice) return row ? row->preset : nullptr;
  if (!voice_ || voice_->id != row->key) {
    voice_.reset();
    if (library_ && row->index < static_cast<int>(library_->patches().size())) voice_ = voiceSound(library_->patches()[row->index]);
  }
  return voice_ ? &*voice_ : nullptr;
}
void SoundPanel::stop(Context& c) {
  if (listen_) c.session.auditionSound(nullptr);
  c.session.preview({}, false);
  listen_ = false;
  preview_.clear();
}
void SoundPanel::close(Context& c) {
  stop(c);
  open_ = false;
  confirm_ = false;
  visible_.clear();
  all_.clear();
  draft_.clear();
  voice_.reset();
}
bool SoundPanel::fresh(Context& c) {
  if (!open_) return false;
  if (c.track != track_ || c.session.projectGeneration() != generation_) {
    close(c);
    return false;
  }
  return true;
}
void SoundPanel::open(Context& c) {
  if (c.session.take()) {
    c.flash = "Finish recording before trying sounds";
    return;
  }
  close(c);
  try {
    track_ = c.track;
    generation_ = c.session.projectGeneration();
    draft_ = voiceDraft(c.session.song().harmony);
    slot_ = 0;
    minimum_ = 1;
    for (const auto& chord : draft_) minimum_ = std::max(minimum_, static_cast<int>(chord.pitches.size()));
    family_ = engine_ = 0;
    families_ = {"All"};
    current_.clear();
    const auto instrument = c.session.track(track_).engine;
    if (instrument == EngineType::Sampler || instrument == EngineType::Drum) current_ = engineKey(instrument);
    query_.clear();
    compatible_ = starred_ = false;
    all_ = soundLibrary(c.session.paths(), &bad_);
    library_ = c.session.library();
    libraryAt_ = library_ ? library_->generation() : 0;
    kits_ = c.session.listKits();
    if (!reading_.valid())
      reading_ = std::async(std::launch::async, [paths = c.session.paths()] {
        try {
          return listMultisamples(paths);
        } catch (const std::exception&) {
          return std::vector<MultisampleEntry>{};
        }
      });
    for (const auto& s : all_) {
      if (std::find(families_.begin(), families_.end(), s.family) == families_.end()) families_.push_back(s.family);
      if (current_.empty() && sameSound(c.session, track_, s)) current_ = s.id;
    }
    if (std::find(families_.begin(), families_.end(), "Drums") == families_.end()) families_.push_back("Drums");
    if (library_ && !library_->patches().empty()) families_.push_back("DX7");
    if (!sampled_.empty()) families_.push_back("Sampled");
    try {
      stars_ = readStars(c);
    } catch (const std::exception&) {
      stars_.clear();
      c.flash = "Could not read sound stars";
    }
    open_ = true;
    filter(c, current_);
    if (bad_) c.flash = "Skipped " + std::to_string(bad_) + " damaged sound files";
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
}
void SoundPanel::gather(Context& c) {
  bool changed = false;
  if (reading_.valid() && reading_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    sampled_ = reading_.get();
    if (!sampled_.empty() && std::find(families_.begin(), families_.end(), "Sampled") == families_.end()) families_.push_back("Sampled");
    changed = !sampled_.empty() && (!query_.empty() || families_[family_] == "Sampled");
  }
  if (library_ && library_->generation() != libraryAt_) {
    libraryAt_ = library_->generation();
    voice_.reset();
    changed = true;
  }
  if (changed) filter(c, selection() ? selection()->id() : std::string());
}
void SoundPanel::select(Context& c, int index) {
  confirm_ = false;
  selected_ = std::clamp(index, 0, std::max(0, static_cast<int>(visible_.size()) - 1));
  const auto* next = sound();
  if (!next || (listen_ && !follow_ && preview_ != next->id)) {
    const bool heard = !preview_.empty();
    stop(c);
    if (heard && follow_ && selection() && selection()->kind != Row::Kind::Editor) playRow(c);
  }
  else if (listen_ && preview_ != next->id)
    hear(c, mode_);
}
void SoundPanel::filter(Context& c, const std::string& preferred) {
  visible_.clear();
  int cursor = 0;
  if (!family_ && !compatible_ && !starred_) {
    for (auto type : samplers) {
      if (engine_ && types[engine_] != type) continue;
      const auto& entry = instrumentOption(type);
      if (!matchesSoundText(std::string(entry.name) + " " + entry.description + " " + engineLabel(type), query_))
        continue;
      if (preferred == engineKey(type)) cursor = static_cast<int>(visible_.size());
      visible_.push_back({Row::Kind::Editor, type});
    }
    // On a fresh track keep the first playable sound ready for Space.
    if (preferred.empty() && query_.empty() && !engine_) cursor = static_cast<int>(visible_.size());
  }
  const auto& family = families_[family_];
  auto add = [&](Row row) {
    if (preferred == row.id()) cursor = static_cast<int>(visible_.size());
    visible_.push_back(std::move(row));
  };
  auto wanted = [&](EngineType type) { return (!engine_ || types[engine_] == type) && !starred_; };
  auto addKits = [&] {
    if ((family_ && family != "Drums") || !wanted(EngineType::Drum) || compatible_) return;
    for (int i = 0; i < static_cast<int>(kDrumKits.size()); ++i) {
      const auto& kit = kDrumKits[i];
      if (matchesSoundText(std::string(kit.name) + " drum kit drums " + std::string(kit.description), query_))
        add({Row::Kind::Kit, EngineType::Drum, nullptr, i, std::string(kit.name) + " kit", "kit:" + std::string(kit.id)});
    }
    for (int i = 0; i < static_cast<int>(kits_.size()); ++i)
      if (matchesSoundText(kits_[i] + " drum kit drums saved", query_))
        add({Row::Kind::SavedKit, EngineType::Drum, nullptr, i, kits_[i], "saved:" + kits_[i]});
  };
  if (family_) addKits();
  for (const auto& s : all_) {
    if (family_ && family != s.family) continue;
    if (engine_ && types[engine_] != s.engine) continue;
    if (compatible_ && s.voices() < minimum_) continue;
    if (starred_ && !stars_.contains(s.id)) continue;
    if (!matchesSound(s, query_)) continue;
    add({Row::Kind::Preset, s.engine, &s});
  }
  if (!family_) addKits();
  // The big collections join once there is something to look for.
  const bool looking = query_.size() >= 2;
  if ((!family_ && looking) || family == "Sampled")
    if (wanted(EngineType::Sampler))
      for (int i = 0; i < static_cast<int>(sampled_.size()); ++i) {
        const auto& item = sampled_[i];
        if (matchesSoundText(item.name + " sampled multisample " + item.file.stem().string() + " " +
                                 item.file.parent_path().filename().string(), query_))
          add({Row::Kind::Sampled, EngineType::Sampler, nullptr, i, item.name, item.file.string()});
      }
  if (library_ && ((!family_ && (looking || starred_)) || family == "DX7") && (!engine_ || types[engine_] == EngineType::Fm))
    for (int i : library_->filter(query_, {}, starred_)) {
      const auto& patch = library_->patches()[i];
      add({Row::Kind::Voice, EngineType::Fm, nullptr, i, patch.name, "dx7:" + std::to_string(patch.id)});
    }
  select(c, cursor);
}
// Kits play their pads, sampled instruments one of their files.
void SoundPanel::playRow(Context& c) {
  const auto* row = selection();
  if (!row) return;
  if (row->kind == Row::Kind::Kit) {
    c.session.auditionSound(previewKit(planKit(c.session, track_, {row->index, KitLoad::Kit})));
    listen_ = true;
    preview_ = row->id();
  } else if (row->kind == Row::Kind::Sampled) {
    c.session.preview(sampled_.at(row->index).file, true);
    preview_ = row->id();
  } else
    c.flash = row->kind == Row::Kind::SavedKit ? "Enter loads the kit" : "Enter opens the instrument · Ctrl+B browses samples in its editor";
}
void SoundPanel::hear(Context& c, Hear mode) {
  auto* entry = sound();
  if (!entry || !open_) return;
  if (c.session.take()) {
    stop(c);
    c.flash = "Finish recording before trying sounds";
    return;
  }
  if (mode == Hear::Chord && draft_.empty()) {
    c.flash = "Add a chord under C before trying the draft";
    return;
  }
  try {
    std::vector<int> notes;
    if (mode == Hear::Note)
      notes = {pitch_};
    else if (mode == Hear::Chord)
      notes = draft_[slot_].pitches;
    c.session.auditionSound(prepareSound(*entry, track_, notes, velocity_));
    mode_ = mode;
    listen_ = true;
    preview_ = entry->id;
    if (entry->voices() < static_cast<int>(notes.size()))
      c.flash = "Needs " + std::to_string(notes.size()) + " voices · v filters sounds";
    else if (c.session.param({static_cast<uint16_t>(track_), kMute}) > .5f)
      c.flash = "Track is muted";
  } catch (const std::exception& ex) {
    stop(c);
    c.flash = ex.what();
  }
}
void SoundPanel::star(Context& c) {
  if (!sound()) return;
  auto id = sound()->id;
  if (selection()->kind == Row::Kind::Voice) {
    const auto& patch = library_->patches().at(selection()->index);
    const bool on = !patch.favourite;
    c.session.library()->setFavourite(patch.id, on);
    c.flash = on ? "Voice starred" : "Star removed";
    return;
  }
  auto list = readStars(c);
  if (list.contains(id))
    list.erase(id);
  else {
    if (list.size() >= 8192) throw std::invalid_argument("Sound star list full");
    list.insert(id);
  }
  std::string error;
  if (!writeFileAtomic(starFile(c), nlohmann::json(list).dump() + "\n", error)) throw std::runtime_error(error);
  stars_ = std::move(list);
  if (starred_) filter(c, id);
  c.flash = stars_.contains(id) ? "Sound starred" : "Star removed";
}
void SoundPanel::save(Context& c) {
  stop(c);
  (void)captureSound(c.session, track_, "Voice");  // check that this strip has a sound
  prompt(c, "Save the track's current synth as", {}, [this](Context& ctx, const std::string& name) {
    if (!fresh(ctx)) return;
    try {
      auto saved = captureSound(ctx.session, track_, name);
      saveSound(ctx.session.paths(), saved);
      open(ctx);
      family_ = static_cast<int>(std::find(families_.begin(), families_.end(), "Mine") - families_.begin());
      if (family_ == static_cast<int>(families_.size())) family_ = 0;
      filter(ctx, saved.id);
      ctx.flash = "Saved " + saved.id;
    } catch (const std::exception& ex) {
      ctx.flash = ex.what();
    }
  });
}
bool SoundPanel::handle(Context& c, const Event& e) {
  if (!fresh(c) || e == key('?') || e == key('p')) return false;
  auto is = [&](char ch) { return e == key(ch); };
  auto count = static_cast<int>(visible_.size());
  auto here = selection() ? selection()->id() : std::string();
  if (e != Event::Return) confirm_ = false;
  try {
    if (e == Event::Escape) {
      close(c);
      c.flash = "Sound audition ended";
    } else if (e == Event::Return && selection()) {
      const auto& entry = *selection();
      if (c.session.take() || c.session.review()) throw std::runtime_error("Finish recording before changing the instrument");
      const auto original = c.session.track(track_).engine;
      if (!confirm_ && original != EngineType::None && original != entry.engine) {
        confirm_ = true;
        c.flash = "Replace instrument · Enter again to load, Esc cancels";
        return true;
      }
      std::string name = entry.kind == Row::Kind::Editor ? instrumentOption(entry.engine).name
                         : entry.preset                  ? entry.preset->name
                                                         : entry.name;
      const Row row = entry;
      const auto voice = sound() ? std::optional(*sound()) : std::nullopt;
      stop(c);
      if (row.kind == Row::Kind::Kit)
        c.session.applyKit(track_, {row.index, KitLoad::Kit});
      else {
        if (row.engine != original && !voice) c.session.setEngine(track_, row.engine);
        std::string error;
        if (voice)
          c.session.applySound(track_, *voice);
        else if (row.kind == Row::Kind::SavedKit) {
          if (!c.session.loadKit(track_, c.session.paths().kitFile(row.name), error)) throw std::runtime_error(error);
        } else if (row.kind == Row::Kind::Sampled) {
          const auto found = findMultisample(c.session.paths(), sampled_.at(row.index).file);
          if (found.zones.empty()) throw std::runtime_error("Its files are missing · scan the folder again");
          std::vector<PadState> zones;
          for (const auto& zone : found.zones) zones.push_back({abbreviateHome(zone.file.string()), zone.root});
          c.session.setZones(track_, zones, found.name);
          name += " · " + std::to_string(zones.size()) + " notes";
        }
      }
      close(c);
      c.flash = "Loaded " + name + " on track " + std::to_string(track_ + 1);
    } else if (selection() && !sound() && (is(' ') || is('l') || is('c') || is('z') || is('*'))) {
      if (selection()->kind == Row::Kind::Editor || is('*'))
        c.flash = "Enter opens the instrument · Ctrl+B browses samples in its editor";
      else
        playRow(c);
    } else if (is('l'))
      hear(c, Hear::Keys);
    else if (is(' '))
      hear(c, c.module.transport().playing.load() ? Hear::Keys : Hear::Note);
    else if (is('z'))
      hear(c, Hear::Note);
    else if (is('c'))
      hear(c, Hear::Chord);
    else if (is('o'))
      stop(c);
    else if (e == Event::F5 || e == Event::F6 || e == Event::F7) {
      if (sound()) hear(c, Hear::Keys);
      if (e == Event::F5)
        c.session.play();
      else
        playCursor(c, e == Event::F7 ? LoopMode::Pattern : LoopMode::Once);
    } else if (is('a')) {
      follow_ = !follow_;
      c.flash = follow_ ? "Hear as you browse" : "Space to hear each sound";
    } else if (is('s'))
      save(c);
    else if (is('*'))
      star(c);
    else if (is('[') || is(']') || is('-') || is('+') || is('=')) {
      auto step = is('[') ? -12 : is(']') ? 12 : is('-') ? -1 : 1;
      pitch_ = std::clamp(pitch_ + step, 0, 127);
      hear(c, Hear::Note);
    } else if ((is('<') || is('>')) && !draft_.empty()) {
      int slots = static_cast<int>(draft_.size());
      slot_ = (slot_ + slots + (is('>') ? 1 : -1)) % slots;
      hear(c, Hear::Chord);
    } else if (is('y')) {
      promptNumber(
          c, "Audition velocity", velocity_, 1, 127,
          [this](Context& ctx, double value) {
            velocity_ = static_cast<int>(value);
            if (listen_) hear(ctx, mode_);
          },
          true);
    } else if (e == Event::ArrowUp || e == Event::ArrowDown)
      select(c, selected_ + (e == Event::ArrowDown ? 1 : -1));
    else if (e == Event::PageDown || e == Event::PageUp)
      select(c, selected_ + (e == Event::PageDown ? 1 : -1) * std::max(1, c.height - 11));
    else if (e == Event::Home || e == Event::End)
      select(c, e == Event::Home ? 0 : count - 1);
    else if (is('/')) {
      prompt(c, "Search sounds", query_, [this](Context& ctx, const std::string& q) {
        query_ = q;
        filter(ctx);
      });
    } else if (e == Event::Tab || e == Event::TabReverse || e == Event::ArrowLeft || e == Event::ArrowRight ||
               is('v') || is('0') || is('f') || is('u')) {
      int families = static_cast<int>(families_.size()), typesCount = static_cast<int>(types.size());
      if (e == Event::Tab || e == Event::TabReverse)
        family_ = (family_ + families + (e == Event::Tab ? 1 : -1)) % families;
      else if (e == Event::ArrowLeft || e == Event::ArrowRight)
        engine_ = (engine_ + typesCount + (e == Event::ArrowRight ? 1 : -1)) % typesCount;
      else if (is('v')) {
        if (draft_.empty()) throw std::runtime_error("Add chords with C to filter by polyphony");
        compatible_ = !compatible_;
      } else if (is('f'))
        starred_ = !starred_;
      else {
        family_ = engine_ = 0;
        query_.clear();
        compatible_ = starred_ = false;
        if (is('u')) {
          auto found = std::find(families_.begin(), families_.end(), "Mine");
          if (found == families_.end())
            c.flash = "s saves your own patch";
          else
            family_ = static_cast<int>(found - families_.begin());
        }
      }
      filter(c, here);
    } else
      c.flash = count ? "Esc to return · ? all keys" : "0 clears filters";
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
  return true;
}

Hints SoundPanel::hints() const {
  if (selection() && !sound())
    return {{"↑↓", "Choose"}, {"⏎", confirm_ ? "Replace" : "Open"}, {"/", "Search"}, {"←→", "Engine"},
            {"0", "All"}, {"Esc", "Close"}, {"Tab", "Family"}, {"u", "My sounds"}, {"f", "Starred"}};
  return {{"↑↓", "Sound"},
          {"Spc", "Hear"},
          {"l", "Live keys"},
          {"o", "Original"},
          {"⏎", "Load"},
          {"Esc", "Close"},
          {"/", "Search words"},
          {"←→", "Engine"},
          {"Tab", "Family"},
          {"*", "Star selected sound"},
          {"f", "Show stars only"},
          {"u", "My sounds"},
          {"s", "Save current track's instrument"},
          {"v", "Filter to fit the entire chord draft"},
          {"0", "Clear filters"},
          {"a", "Hear each selection while browsing"},
          {"z", "Try one key"},
          {"[ ]", "Octave"},
          {"- +", "Semitone"},
          {"y", "Audition velocity"},
          {"c", "Try a chord in the draft"},
          {"< >", "Another draft slot"},
          {"F5", "Hear in song"},
          {"F6", "Hear from cursor"},
          {"F7", "Hear in pattern loop"},
          {"F8", "Stop and return to original"}};
}
namespace {
Element contour(const SynthSound& entry, int width, int height, Color ink) {
  int w = std::max(8, 2 * width), h = std::max(4, 4 * height);
  Canvas plot(w, h);
  auto seconds = [&](const char* key) { return std::max(.3, std::log1p(entry.get(key) * .008)); };
  const auto a = seconds("amp.attack"), d = seconds("amp.decay"), r = seconds("amp.release");
  auto scale = (w - 3) / (a + d + r + 2.);
  const int peak = 1 + static_cast<int>(a * scale);
  int hold = std::min(w - 2, 1 + static_cast<int>((a + d) * scale));
  int letGo = std::min(w - 2, 1 + static_cast<int>((a + d + 2.) * scale));
  auto level = static_cast<int>(std::lround((1. - entry.get("amp.sustain")) * (h - 3))) + 1;
  for (int x = 0; x < w; x += 2) plot.DrawPoint(x, h - 1, true, palette::border);
  for (int i : {peak, hold, letGo})
    for (int y = 0; y < h; y += 2) plot.DrawPoint(i, y, true, palette::borderSubtle);
  plot.DrawPointLine(0, h - 1, peak, 1, ink);
  plot.DrawPointLine(peak, 1, hold, level, ink);
  plot.DrawPointLine(hold, level, letGo, level, ink);
  plot.DrawPointLine(letGo, level, w - 1, h - 1, ink);
  for (auto [x, y] : {std::pair{peak, 1}, std::pair{hold, level}, std::pair{letGo, level}})
    plot.DrawPointCircleFilled(x, y, 1, palette::value);
  return canvas(std::move(plot));
}
}  // namespace
Element SoundPanel::about(Context& c, const Row& row, int width) const {
  Elements info{text(" " + fit(row.name, width)) | color(engineColor(row.engine)) | bold};
  if (row.kind == Row::Kind::Sampled) {
    const auto& item = sampled_.at(row.index);
    char seconds[32];
    std::snprintf(seconds, sizeof seconds, "%.1f s", item.seconds);
    info.push_back(text(" " + std::to_string(item.notes) + " recorded notes, " + noteName(item.low) + " to " + noteName(item.high) + " · " + seconds) |
                   color(palette::value));
    info.push_back(text(" " + fitTail(item.file.parent_path().string(), width)) | color(palette::faint));
    info.push_back(text(""));
    info.push_back(paragraph("Each key plays the nearest recorded note. Space hears one of them.") | color(palette::text));
  } else {
    if (row.kind == Row::Kind::Kit) info.push_back(paragraph(std::string(kDrumKits[row.index].description)) | color(palette::value));
    info.push_back(text(""));
    const auto saved = row.kind == Row::Kind::SavedKit ? std::optional(c.session.kitSummary(row.name)) : std::nullopt;
    Elements left, right;
    for (int pad = 0; pad < DrumEngine::kPads; ++pad) {
      const auto name = saved ? std::filesystem::path(saved->samples[pad]).stem().string() : std::string(kDrumPieces[pad].name);
      (pad < 8 ? left : right).push_back(hbox({text(" " + padded(pad + 1) + " ") | color(palette::dim),
                                               text(fit(name.empty() ? "—" : name, width / 2 - 5)) | color(palette::text)}));
    }
    info.push_back(hbox({vbox(std::move(left)) | size(WIDTH, EQUAL, width / 2), vbox(std::move(right)) | flex}));
  }
  return vbox(std::move(info));
}
Element SoundPanel::render(Context& c) {
  gather(c);
  auto* entry = sound();
  auto button = [&](char ch, std::string label, Color ink, bool on = false) {
    return c.button(badge(std::move(label), ink, on), key(ch));
  };
  const int total = static_cast<int>(visible_.size());
  bool narrow = c.width < 96;
  const auto& tr = c.session.track(track_);
  std::string target = std::to_string(track_ + 1) + " " + instrumentOption(tr.engine).name;
  auto title = hbox({badge("SOUNDS", palette::accent), text("  Track " + target) | bold, filler(),
                     button('o', listen_ ? "o Original" : "Original", palette::lilac, !listen_),
                     button('l', listen_ ? "● LIVE" : "l Live", palette::green, listen_),
                     button('a', follow_ ? "a Follow" : "a Manual", palette::value)});
  const auto engine = engine_ ? instrumentOption(types[engine_]).name : "Any";
  std::string term = query_.empty() ? "Search" : query_;
  auto filters =
      hbox({button('/', "/ " + fit(term, std::max(6, c.width - 66)), palette::value, !query_.empty()), filler(),
            c.button(badge("Tab " + families_[family_], palette::lilac, family_ != 0), Event::Tab),
            c.button(badge("↔ " + std::string(engine), palette::value, engine_ != 0), Event::ArrowRight),
            button('v', draft_.empty() ? "v Fit" : "v " + std::to_string(minimum_) + "+", palette::green, compatible_),
            button('f', narrow ? "f ★" : "f Starred", palette::accent, starred_), button('0', "0 All", palette::dim)});
  int listWidth = std::clamp(c.width * 45 / 100, 25, 62);
  int rows = std::max(3, c.height - 10);
  int first = std::clamp(selected_ - rows / 2, 0, std::max(0, total - rows));
  Elements list;
  for (int i = first; i < std::min(first + rows, total); ++i) {
    bool active = i == selected_;
    const auto& choice = visible_[i];
    if (!choice.preset && choice.kind != Row::Kind::Editor) {
      const bool voice = choice.kind == Row::Kind::Voice;
      const auto col = active ? palette::bg : engineColor(choice.engine);
      const bool starred = voice && library_->patches()[choice.index].favourite;
      Elements row = {text(starred ? "★ " : current_ == choice.key ? "◆ " : "  ") | color(active ? palette::bg : palette::accent),
                      text(fit(choice.name, listWidth - (narrow ? 16 : 26))) | bold | flex,
                      text(engineLabel(choice.engine)) | size(WIDTH, EQUAL, 5) | color(col)};
      if (!narrow)
        row.push_back(text(voice ? "DX7" : choice.kind == Row::Kind::Sampled ? "Sampled" : "Kit") | size(WIDTH, EQUAL, 10) |
                      color(active ? palette::bg : palette::dim));
      row.push_back(text(voice ? "8 v" : choice.kind == Row::Kind::Sampled ? std::to_string(sampled_[choice.index].notes) + " n" : "16 p") |
                    size(WIDTH, EQUAL, 5));
      auto line = hbox(std::move(row)) | color(active ? palette::bg : palette::text);
      if (active) line = line | bgcolor(palette::accent);
      list.push_back(c.item(line, [this, i](Context& ctx) { select(ctx, i); }, {}, key(' ')));
      continue;
    }
    if (!choice.preset) {
      const auto& option = instrumentOption(choice.engine);
      const auto ink = active ? palette::bg : engineColor(choice.engine);
      auto line = hbox({text(current_ == choice.id() ? "◆ " : "  "), text(option.name) | bold, filler(),
                        text(choice.engine == EngineType::Drum ? "16 pads " : "Keys ")}) |
                  color(ink);
      if (active) line = line | bgcolor(palette::accent);
      list.push_back(c.item(line, [this, i](Context& ctx) { select(ctx, i); }));
      continue;
    }
    const auto& item = *choice.preset;
    auto col = active ? palette::bg : engineColor(item.engine);
    Elements row;
    row.reserve(5);
    const auto* marker = stars_.contains(item.id) ? "★ " : current_ == item.id ? "◆ " : "  ";
    row.push_back(text(marker) | color(active ? palette::bg : palette::accent));
    row.push_back(text(fit(item.name, listWidth - (narrow ? 16 : 26))) | bold | flex);
    row.push_back(text(engineLabel(item.engine)) | size(WIDTH, EQUAL, 5) | color(col));
    if (!narrow) row.push_back(text(item.family) | size(WIDTH, EQUAL, 10) | color(active ? palette::bg : palette::dim));
    row.push_back(text((item.voices() == 1 ? "mono" : std::to_string(item.voices()) + " v")) | size(WIDTH, EQUAL, 5));
    auto line = hbox(std::move(row)) | color(active ? palette::bg : palette::text);
    if (active) line = line | bgcolor(palette::accent);
    list.push_back(c.item(line, [this, i](Context& ctx) { select(ctx, i); }, {}, key(' ')));
  }
  if (!selection()) list.push_back(text(" No matches · 0 clears") | color(palette::dim));
  list.push_back(filler());
  std::string listName = std::to_string(total ? selected_ + 1 : 0) + " / " + std::to_string(total);
  const int available = static_cast<int>(all_.size() + samplers.size() + kDrumKits.size() + kits_.size() + sampled_.size() +
                                         (library_ ? library_->patches().size() : 0));
  if (total != available) listName += " of " + std::to_string(available);
  auto left = pane(listName, vbox(list), true) | size(WIDTH, EQUAL, listWidth);
  const int w = std::max(15, c.width - listWidth - 5);
  Elements info;
  if (entry) {
    auto ink = engineColor(entry->engine);
    info.push_back(hbox({text(" " + fit(entry->name, w - 15)) | color(ink) | bold, filler(),
                         button('*', stars_.contains(entry->id) ? "★ Starred" : "☆ Star", palette::accent)}));
    info.push_back(text(" " + fit(entry->id, w)) | color(palette::dim));
    info.push_back(
        text(" " + fit(std::string(engineLabel(entry->engine)) + " · " + entry->model() + " · " + entry->family, w)) |
        color(palette::value));
    info.push_back(paragraph(entry->description) | size(WIDTH, LESS_THAN, w + 1));
    if (c.height >= 24) {
      const int plotHeight = std::clamp((c.height - 14) / 4, 2, 6);
      info.push_back(contour(*entry, w, plotHeight, ink));
      auto value = [&](std::string key) {
        auto table = engineParams(entry->engine);
        auto it = std::find_if(table.begin(), table.end(), [&](auto& p) { return key == p.key; });
        return formatValue(*it, entry->get(key));
      };
      info.push_back(hbox({text(" A " + value("amp.attack")), filler(), text("D " + value("amp.decay")), filler(),
                           text("S " + value("amp.sustain")), filler(), text("R " + value("amp.release") + " ")}) |
                     color(palette::dim));
    }
    if (c.height >= 27) {
      auto table = engineParams(entry->engine);
      std::vector<std::string> keys;
      switch (entry->engine) {
        case EngineType::Plaits:
          keys = {"harmonics", "timbre", "morph", "lpg.decay"};
          break;
        case EngineType::Fm:
          keys = {"bright", "velocity", "feedback", "detune"};
          break;
        case EngineType::Chip:
          keys = {"bits", "warp", "cutoff", "resonance"};
          break;
        case EngineType::Acid:
          keys = {"cutoff", "envmod", "resonance", "slide"};
          break;
        default:
          break;
      }
      for (auto& name : keys) {
        auto it = std::find_if(table.begin(), table.end(), [&](auto& p) { return name == p.key; });
        if (it == table.end()) continue;
        auto val = entry->get(name);
        info.push_back(hbox({text(" " + std::string(it->label)) | size(WIDTH, EQUAL, 13),
                             valueBar(toNormalized(*it, val), std::max(3, w - 26), ink), filler(),
                             text(formatValue(*it, val) + " ")}));
      }
    }
    info.push_back(filler());
    if (!draft_.empty()) {
      auto& slot = draft_[slot_];
      auto need = static_cast<int>(slot.pitches.size());
      auto match = std::to_string(need) + " / " + std::to_string(entry->voices()) + " voices";
      info.push_back(
          hbox({button('c', "c " + fit(slot.name, w - 19), palette::lilac, listen_ && mode_ == Hear::Chord), filler(),
                text(match + " ") | color(need > entry->voices() ? palette::record : palette::green)}));
    }
    info.push_back(hbox(
        {button('z', "z " + noteName(pitch_), palette::value, listen_ && mode_ == Hear::Note),
         button('y', "y Vel " + std::to_string(velocity_), palette::dim), filler(),
         text(std::to_string(c.module.status().trackVoices[track_].load()) + " active ") | color(palette::green)}));
  } else if (const auto* choice = selection(); choice && choice->kind != Row::Kind::Editor) {
    info.push_back(about(c, *choice, w));
    info.push_back(filler());
    info.push_back(c.button(badge(confirm_ ? "⏎ Confirm replacement" : "⏎ Load", palette::accent), Event::Return));
  } else if (choice) {
    const auto& option = instrumentOption(choice->engine);
    const bool pads = choice->engine == EngineType::Drum;
    const bool existing = tr.engine == choice->engine;
    info.push_back(text(" " + std::string(option.name)) | color(engineColor(choice->engine)) | bold);
    info.push_back(text(" " + fit(option.description, w)) | color(palette::value));
    info.push_back(text(""));
    info.push_back(paragraph(existing ? "Reopen the editor with your samples and settings."
                                      : pads ? "Load a file on each pad or press K in the editor for a built-in kit."
                                             : "Load a file, choose a root note and set the loop points.") | color(palette::text));
    info.push_back(filler());
    info.push_back(c.button(badge(confirm_ ? "⏎ Confirm replacement" : "⏎ Open instrument", palette::accent), Event::Return));
  } else {
    info.push_back(text(" Choose another filter") | color(palette::dim));
  }
  auto right = pane("Instrument", vbox(info), false) | flex;
  std::string note = !listen_ ? "Space tries a sound · l listens to MIDI · s saves the current instrument"
                              : "Temporary sound · uses strip FX · engine automation and mappings stay on the original";
  if (selection() && selection()->kind == Row::Kind::Editor) note = "Enter opens this track · Ctrl+B in the editor browses samples";
  if (query_.empty() && !family_ && !listen_ && library_ && !library_->patches().empty())
    note = "/ also searches your DX7 voices" + std::string(sampled_.empty() ? "" : " and sampled instruments") + " · try “warm pad” or “bass is:dark”";
  if (confirm_) note = "Changing engines resets instrument mappings and bypasses its lanes · Enter loads";
  auto foot = text(" " + fit(note, c.width - 2)) | color(confirm_ ? palette::record : palette::dim);
  return vbox({title, filters, hbox({left, right}) | flex, foot});
}
}  // namespace ion::ui
