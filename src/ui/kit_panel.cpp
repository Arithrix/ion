#include "ui/kit_panel.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "ui/sample_view.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
using namespace std::chrono_literals;
constexpr std::string_view keys = "zxcvasdfqwer1234";
constexpr const char* modes[] = {"Full kit", "Sounds", "Fill empty", "One pad"};
constexpr const char* tips[] = {"Reset pad settings · keep the strip mix", "Change sounds · keep pad controls",
                                "Set up only empty pads", "Swap one sample · keep its controls"};
constexpr int count = static_cast<int>(kDrumKits.size());
constexpr int pieces = DrumEngine::kPads;
int wrap(int i, int n) {
  return (i + n) % n;
}
}  // namespace

int KitPanel::pad() const {
  return edit_.mode == KitLoad::One ? edit_.pad : edit_.piece;
}
void KitPanel::open(Context& c) {
  if (c.session.take() || c.session.review()) {
    c.flash = "Finish recording before trying drum kits";
    return;
  }
  track_ = c.track;
  generation_ = c.session.projectGeneration();
  visible_ = true;
  confirm_ = false;
  notice_.clear();
  edit_ = {};
  edit_.piece = edit_.pad = std::clamp(c.pad[c.track], 0, pieces - 1);
  const auto& strip = c.session.track(track_);
  if (strip.engine == EngineType::Drum) {
    if (auto key = builtinDrum(strip.pads[edit_.pad].sample))
      edit_.kit = key->kit;
    else if (auto first = builtinDrum(strip.pads.front().sample))
      edit_.kit = first->kit;
  }
  warm();
}

void KitPanel::original(Context& c) {
  waiting_ = startPattern_ = false;
  pending_.fill(0);
  if (live_) c.session.auditionSound(nullptr);
  live_ = false;
  heard_.reset();
}
void KitPanel::stop(Context& c) {
  if (!active()) return;
  original(c);
  if (started_) c.session.stop();
  started_ = confirm_ = false;
}
void KitPanel::close(Context& c) {
  stop(c);
  visible_ = false;
}
void KitPanel::warm() {
  if (job_.valid() || ready_[edit_.kit]) return;
  // The loader and kit panel share the factory cache. Rendering a new
  // family never delays the terminal's input loop or the audio callback.
  job_ = std::async(std::launch::async, [kit = edit_.kit] {
    for (int i = 0; i < pieces; ++i) drumSample({kit, i});
    return kit;
  });
}
void KitPanel::tick(Context& c) {
  if (active() && (c.session.projectGeneration() != generation_ || c.track != track_)) close(c);
  try {
    if (job_.valid() && job_.wait_for(0ms) == std::future_status::ready) {
      auto kit = job_.get();
      ready_[kit] = true;
      if (active()) warm();
    }
    if (active() && waiting_ && ready_[edit_.kit]) fire(c);
  } catch (const std::exception& e) {
    original(c);
    notice_ = e.what();
  }
}
void KitPanel::fire(Context& c) {
  if (c.session.take() || c.session.review()) {
    original(c);
    notice_ = "Finish recording first";
    return;
  }
  const auto plan = planKit(c.session, track_, edit_);
  bool reload = !live_ || !heard_ || heard_->mode != edit_.mode || heard_->kit != edit_.kit ||
                heard_->resetKeys != edit_.resetKeys || (edit_.mode == KitLoad::One && edit_ != *heard_);
  auto sound = reload ? previewKit(plan) : std::make_unique<SoundPreview>();
  sound->track = track_;
  bool hit = false;
  for (int i = 0; i < pieces; ++i)
    if (pending_[i]) {
      int key = plan.trigger(i);
      sound->strike[key] = pending_[i];
      if (plan.files[i].empty()) notice_ = "No sound on pad " + std::to_string(i + 1);
      hit = true;
    }
  if (hit || reload) c.session.auditionSound(std::move(sound));
  pending_.fill(0);
  heard_ = edit_;
  waiting_ = false;
  live_ = true;
  if (c.session.param({static_cast<uint16_t>(track_), kMute}) > .5f) notice_ = "Track muted · check Mixer";
  if (startPattern_) {
    startPattern_ = false;
    if (c.session.followsClock()) {
      notice_ = "Play from your external MIDI clock";
      return;
    }
    started_ = true;
    c.session.play({c.cursor.global(c.session) - c.cursor.row, LoopMode::Pattern});
  }
}
void KitPanel::audition(Context& c, bool strike) {
  notice_.clear();
  if (strike) pending_[pad()] = static_cast<uint8_t>(velocity_);
  waiting_ = true;
  warm();
  if (ready_[edit_.kit]) fire(c);
}
void KitPanel::update(Context& c, KitSelection settings, bool strike) {
  const auto old = edit_;
  confirm_ = false;
  notice_.clear();
  if (settings.mode != KitLoad::Kit) settings.resetKeys = false;
  if (settings.mode != KitLoad::One) settings.pad = settings.piece;
  const bool changed = settings.kit != old.kit || settings.mode != old.mode || settings.resetKeys != old.resetKeys ||
                       (settings.mode == KitLoad::One && old != settings);
  if (changed) pending_.fill(0);
  edit_ = settings;
  warm();
  if (strike || ((live_ || waiting_) && changed)) audition(c, strike);
}
void KitPanel::commit(Context& c) {
  if (c.session.take() || c.session.review()) {
    c.flash = "Finish recording before loading a kit";
    return;
  }
  const auto plan = planKit(c.session, track_, edit_);
  if (!plan.assigned) {
    notice_ = "No empty pads · m changes mode";
    return;
  }
  if (!confirm_ && (plan.replacing || (plan.newDevice && c.session.track(track_).engine != EngineType::None))) {
    confirm_ = true;
    return;
  }
  const auto name =
      edit_.mode == KitLoad::One ? drumName({edit_.kit, edit_.piece}) : std::string(kDrumKits[edit_.kit].name);
  stop(c);
  c.session.applyKit(track_, edit_);
  c.pad[track_] = pad();
  visible_ = false;
  c.flash = "Loaded " + name + " · " + std::to_string(plan.assigned) + (plan.assigned == 1 ? " pad" : " pads") +
            " · Ctrl+Z restores";
  c.request = Context::Request::ShowInstrument;
}
bool KitPanel::handle(Context& c, const Event& e) {
  if (!active()) return false;
  auto key = [&](char ch) { return e == Event::Character(ch); };
  if (key('?') || key('p')) return false;
  if (c.session.projectGeneration() != generation_ || c.track != track_) {
    close(c);
    return true;
  }
  try {
    if (e == Event::Return) {
      commit(c);
      return true;
    }
    if (e == Event::Escape || key('K')) {
      if (confirm_)
        confirm_ = false;
      else
        close(c);
      return true;
    }
    confirm_ = false;
    auto settings = edit_;
    if (e == Event::ArrowLeft || e == Event::ArrowRight || key('[') || key(']')) {
      settings.kit = wrap(settings.kit + (e == Event::ArrowLeft || key('[') ? -1 : 1), count);
      update(c, settings);
    } else if (e == Event::ArrowUp || e == Event::ArrowDown || e == Event::Home || e == Event::End) {
      settings.piece = e == Event::Home  ? 0
                       : e == Event::End ? pieces - 1
                                         : wrap(settings.piece + (e == Event::ArrowUp ? -1 : 1), pieces);
      update(c, settings);
    } else if (e == Event::Tab || e == Event::TabReverse || key('m') || key('i')) {
      auto index = wrap(static_cast<int>(edit_.mode) + (e == Event::TabReverse ? -1 : 1), 4);
      settings.mode =
          key('i') ? (edit_.mode == KitLoad::One ? KitLoad::Kit : KitLoad::One) : static_cast<KitLoad>(index);
      update(c, settings);
    } else if (key(',') || key('.')) {
      settings.mode = KitLoad::One;
      settings.pad = wrap(settings.pad + (key(',') ? -1 : 1), pieces);
      update(c, settings);
    } else if (key('t')) {
      settings.mode = KitLoad::Kit;
      settings.resetKeys = !settings.resetKeys;
      update(c, settings);
    } else if (key('+') || key('-') || key('='))
      velocity_ = std::clamp(velocity_ + (key('-') ? -5 : 5), 1, 127);
    else if (key('o')) {
      original(c);
      notice_ = "Original instrument · b returns to the kit";
    } else if (key('b')) {
      // Refresh pad state, including controller moves since the last preview.
      heard_.reset();
      audition(c, false);
    } else if (e == Event::F6) {
      if (started_ || startPattern_) {
        c.session.stop();
        started_ = startPattern_ = false;
      } else if (c.session.followsClock()) {
        audition(c, false);
        notice_ = "Play from your external MIDI clock";
      } else {
        startPattern_ = true;
        audition(c, false);
      }
    } else if (key(' '))
      audition(c, true);
    else if (e.is_character() && e.character().size() == 1 && keys.find(e.character()[0]) != std::string_view::npos) {
      settings.piece = static_cast<int>(keys.find(e.character()[0]));
      update(c, settings, true);
    } else
      c.flash = "Space hits · b listens · Enter loads · Esc returns";
  } catch (const std::exception& ex) {
    notice_ = ex.what();
  }
  return true;
}

Hints KitPanel::hints() const {
  if (confirm_) return {{"⏎", "Confirm replacement"}, {"Esc", "Keep current instrument"}};
  return {{"Spc", "Hit"},
          {"← →", "Kit"},
          {"b", "Listen"},
          {"o", "Original"},
          {"m", "Mode"},
          {"⏎", "Load"},
          {"Esc", "Back"},
          {"z…v a…f q…r 1…4", "Play 16 pieces"},
          {"F6", "Loop pattern"},
          {"F8", "Stop"},
          {"i", "One sound"},
          {"t", "Keep / reset trigger keys"},
          {", .", "Destination pad"},
          {"+ -", "Velocity"},
          {"↑ ↓", "Previous / next sound"}};
}

Element KitPanel::pads(Context& c, const KitPlan& plan, int width) {
  Elements rows;
  int cells = std::max(5, (width - 5) / 4);
  const bool tall = c.height >= 23, full = c.height >= 32;
  for (int y = 3; y >= 0; --y) {
    Elements tiles;
    for (int x = 0; x < 4; ++x) {
      int i = 4 * y + x;
      bool focus = i == edit_.piece;
      int target = edit_.mode == KitLoad::One ? edit_.pad : i;
      bool kept = !plan.load[target];
      Color ink = focus ? palette::accent : kept ? palette::dim : palette::value;
      std::string name = kept ? c.session.padName(track_, target) : std::string(kDrumPieces[i].name);
      if (cells < 13 && !kept && hatGroup(i)) name = i == 6 ? "Closed" : i == 8 ? "Pedal" : "Open";
      auto head =
          hbox({text(" " + std::string(1, keys[i]) + " ") | bold | color(palette::bg) | bgcolor(ink),
                text(" " + fit(name, cells - 4)) | bold | color(focus ? palette::bg : palette::text), filler()});
      Elements tile = {head};
      const int trigger = plan.trigger(target);
      const auto keyName = noteName(trigger);
      auto triggerName = cells >= 11 ? std::to_string(trigger) + " " + keyName : keyName;
      const auto head2 = kept ? "kept" : edit_.mode == KitLoad::One ? "→" + padded(target + 1) : padded(i + 1);
      tile.push_back(
          hbox({text(" " + head2) | color(focus ? palette::bg : ink), filler(),
                text(fit(triggerName, cells - (kept ? 6 : 5)) + " ") | color(focus ? palette::bg : palette::dim)}));
      if (full) {
        std::string line;
        if (live_ && ready_[edit_.kit] && !kept)
          line = waveformText(*drumSample({edit_.kit, i}), cells - 2);
        else
          line = kept ? "Keep" : decimal(drumSeconds({edit_.kit, i})) + "s";
        tile.push_back(text(" " + fit(line, cells - 1)) | color(focus ? palette::bg : palette::lilac));
      }
      auto box = vbox(tile) | size(WIDTH, EQUAL, cells) | bgcolor(focus ? palette::accent : palette::raised);
      tiles.push_back(c.button(box, Event::Character(keys[i])));
      if (x < 3) tiles.push_back(filler());
    }
    rows.push_back(hbox(tiles));
    if (y > 0 && tall) rows.push_back(filler());
  }
  return vbox(rows);
}
Element KitPanel::kits(Context& c, int width) {
  Elements list;
  for (int i = 0; i < count; ++i) {
    const auto& kit = kDrumKits[i];
    bool selected = i == edit_.kit;
    auto line = paramRow(padded(i + 1), fit(std::string(kit.name), width - 5), selected, 3);
    list.push_back(c.button(line, Event::Character('b'), [this, i](Context& ctx) {
      auto settings = edit_;
      settings.kit = i;
      update(ctx, settings);
    }));
    if (c.height >= 30 && i < count - 1) list.push_back(text(" "));
  }
  list.push_back(filler());
  if (c.height >= 22) list.push_back(c.button(text(" F6 Loop") | color(palette::lilac), Event::F6));
  if (c.height >= 24) list.push_back(c.button(text(" o Original") | color(palette::value), Event::Character('o')));
  return vbox(list);
}
Element KitPanel::details(Context& c, const KitPlan& plan, int width) {
  const bool one = edit_.mode == KitLoad::One;
  int i = edit_.piece;
  bool kept = !plan.load[pad()];
  const auto key = DrumKey{edit_.kit, i};
  auto name = kept ? c.session.padName(track_, pad()) : drumName(key);
  const auto desc = std::string(kDrumKits[edit_.kit].description);
  const int note = plan.trigger(pad());
  std::string noteText = noteName(note) + " / " + std::to_string(note);
  std::string summary = one ? "Pad " + padded(pad() + 1) + "  ←  " + name : name + "   ·   " + noteText;
  if (width > 65) summary += one ? "   ·   " + noteText : kept ? "   ·   kept" : "   ·   " + drumId(key);
  Elements info = {text(" " + fit(summary, width)) | color(palette::value) | bold};
  if (c.height >= 23) info.push_back(text(" " + fit(desc, width)) | color(palette::dim));
  if (c.height >= 28) {
    std::string hint = one ? ", . Destination pad   ·   choose any sound for this pad"
                       : edit_.mode == KitLoad::Kit
                           ? (edit_.resetKeys ? "t Reset triggers to 36–51" : "t Keep your trigger notes")
                       : edit_.mode == KitLoad::Fill ? "Loaded pads are marked kept"
                                                     : "Existing trigger, tone and choke settings stay";
    info.push_back(text(" " + fit(hint, width)) | color(palette::lilac));
  }
  return vbox(info);
}
Element KitPanel::render(Context& c) {
  const auto plan = planKit(c.session, track_, edit_);
  int left = c.width >= 90 ? 22 : c.width >= 72 ? 17 : 14;
  int right = std::max(10, c.width - left);
  int mode = static_cast<int>(edit_.mode);
  const auto status = waiting_ ? "Preparing" : live_ ? "Listening" : "Original";
  std::string destination = edit_.mode == KitLoad::One ? " → " + padded(edit_.pad + 1) : "";
  Elements options = {
      c.button(badge("m " + std::string(modes[mode]) + destination, palette::lilac, false), Event::Character('m')),
      text(" "),
      c.button(badge("b " + std::string(status), live_ ? palette::green : palette::value, false),
               Event::Character('b')),
      filler(),
      c.button(text(" − ") | color(palette::accent), Event::Character('-')),
      text(std::to_string(velocity_)) | color(palette::value),
      c.button(text(" + ") | color(palette::accent), Event::Character('+'))};
  options.push_back(
      c.button(badge(confirm_ ? "⏎ Yes" : "⏎ Load", confirm_ ? palette::record : palette::accent), Event::Return));
  const auto title = "T" + std::to_string(track_ + 1) + " · " + std::string(kDrumKits[edit_.kit].name) + " · 16 pads";
  std::string msg = notice_;
  if (confirm_) {
    const auto replacing = plan.newDevice ? std::string("this instrument")
                                          : std::to_string(plan.replacing) + (plan.replacing == 1 ? " pad" : " pads");
    msg = "Replace " + replacing + "? Enter confirms · Esc keeps it";
  } else if (msg.empty()) {
    msg = tips[mode];
    if (edit_.mode == KitLoad::Kit) msg += edit_.resetKeys ? " · Keys 36–51" : " · Keep keys";
    if (edit_.mode == KitLoad::One) msg += " · , . choose pad";
    if (edit_.mode == KitLoad::Fill) msg += " · " + std::to_string(plan.assigned) + " free";
  }
  Elements body = {studioBar(c, "DRUM KITS"), hbox(options),
                   hbox({pane("← Kits →", kits(c, left - 2), true) | size(WIDTH, EQUAL, left),
                         pane(title, pads(c, plan, right), live_ ? palette::green : palette::border) | flex}) |
                       flex};
  if (c.height >= 20) body.push_back(details(c, plan, c.width - 2));
  body.push_back(text(" " + fit(msg, c.width - 2)) | color(confirm_          ? palette::record
                                                           : notice_.empty() ? palette::text
                                                                             : palette::accent));
  return vbox(body);
}
}  // namespace ion::ui
