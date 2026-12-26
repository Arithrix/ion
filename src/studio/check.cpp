#include "studio/check.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <numeric>
#include <stdexcept>

#include "engine/sampler/sampler_engine.h"
#include "library/sample_index.h"
#include "project/session.h"
#include "studio/control_position.h"
#include "studio/controls.h"
#include "studio/note_chance.h"
#include "studio/playback_keys.h"
#include "studio/polyphony.h"

namespace ion {
std::optional<double> wrongClipSpeed(const Session& session, const Clip& clip) {
  if (clip.mode != ClipMode::Stretch || clip.beats <= 0 || (clip.offset <= 0 && clip.span <= 0)) return {};
  const auto sample = session.clipSample(clip.file);
  if (!sample) return {};
  const double rest = sample->seconds() - clip.offset, seconds = clip.span > 0 ? std::min(rest, clip.span) : rest;
  const double bpm = sampleAbout(session.paths(), session.resolveSample(clip.file)).bpm;
  if (seconds <= 0 || bpm <= 0) return {};
  const double speed = bpm / (clip.beats * 60 / seconds);  // beats too many: the part is drawn out
  if (std::abs(speed - 1) < 0.04) return {};
  return speed;
}
namespace {
using nlohmann::json;
using Level = Severity;
using Page = CheckPage;
namespace fs = std::filesystem;
constexpr int kParamCount = ParamStore::kScopes * ParamStore::kPerScope;

bool external(const std::string& file) {
  const auto path = expandHome(file).lexically_normal();
  return path.is_absolute() || (!path.empty() && *path.begin() == "..");
}
int trackOf(const std::string& key) {
  const auto dot = key.find('.');
  if (!key.starts_with("track") || dot == key.npos) return -1;
  return trackNumber(std::string_view(key).substr(5, dot - 5)) - 1;
}

// One actionable item per problem and pattern/strip, even for a very
// large number of repeated attacks. Use the first occurrence as a jump.
struct Events {
  int transpose = 0, engine = 0, pad = 0, unmapped = 0, zone = 0, mute = 0, solo = 0, group = 0;
  int skipped = 0, attacks = 0, chanceIndex = -1, externalPitch = 0;
};
struct PatternCheck {
  int first = -1;
  std::vector<int> starts;
  std::array<Events, kMaxTracks> events{};
  std::vector<int> clips;
};
struct VoiceCheck {
  Polyphony poly;
  int missing = 0, need = 0, capacity = 0;
  bool fixed = true;
  CheckLocation at;
};

class Inspector {
 public:
  explicit Inspector(const Session& session, const Timeline& t)
      : s(session), song(session.song()), time(t), patterns(song.patterns.size()) {
    report.loading = s.samplesLoading() > 0;
    for (std::size_t i = 0; i < patterns.size(); ++i) patterns[i].clips.resize(song.patterns[i].clips.size());
    for (int row = 0; row < time.count(); row = time.rows[row].end) {
      auto& p = patterns[time.rows[row].pattern];
      if (p.first < 0) p.first = row;
    }
    auto registerLanes = [&](const auto& lanes) {
      for (const auto& lane : lanes) active[ParamStore::index(lane.ref)] = true;
    };
    registerLanes(t.lanes);
    for (const auto& local : t.local) registerLanes(local);
    for (int tr = 0; tr < song.trackCount(); ++tr) {
      auto& v = voices[tr];
      v.poly = polyphony(s, tr);
      v.fixed = !((v.poly.voices && automated(*v.poly.voices)) || (v.poly.mono && automated(*v.poly.mono)));
    }
    for (uint16_t scope = 0; scope < kScopeCount; ++scope) {
      if (!canSolo(scope) || (isTrack(scope) && scope >= s.trackCount())) continue;
      for (auto param : {kOutput, kMute, kSolo}) {
        if (param == kOutput && scope >= kMaxTracks) continue;
        ParamRef ref{scope, param};
        controls[scope][param] = s.param(ref);
        if (automated(ref)) routeCurves.push_back(ref);
      }
    }
    routing.prepare(controls, s.trackCount());
  }

  ProjectCheck run() {
    if (report.loading)
      add(Level::Info, "media_loading", "Audio files are still loading", "Refresh after loading completes.",
          Page::Library);
    pads();
    lanes(song.lanes, -1);
    for (int i = 0; i < static_cast<int>(patterns.size()); ++i) {
      const auto& p = song.patterns[i];
      if (patterns[i].first < 0 && (!p.notes.empty() || !p.clips.empty() || !p.lanes.empty()))
        add(Level::Info, "unlinked_pattern", "Pattern is outside the arrangement",
            "Add the pattern to the order to include it in playback and export.", Page::Arrange, location(i, 0));
      lanes(p.lanes, i);
    }
    sourceNotes();
    events();
    clips();
    summarize();
    std::stable_sort(report.findings.begin(), report.findings.end(), [](const Finding& a, const Finding& b) {
      if (a.level != b.level) return a.level < b.level;
      if (a.at.absolute < 0 || b.at.absolute < 0) return b.at.absolute < 0 && a.at.absolute >= 0;
      return a.at.absolute < b.at.absolute;
    });
    for (auto& item : report.findings) ++report.counts[static_cast<int>(item.level)];
    return std::move(report);
  }

 private:
  const Session& s;
  const Song& song;
  const Timeline& time;
  std::vector<PatternCheck> patterns;
  std::array<VoiceCheck, kMaxTracks> voices{};
  std::array<bool, kParamCount> active{};
  std::vector<ParamRef> routeCurves;
  GroupRouting routing;
  GroupRouting::Controls controls{};
  int64_t routeFrame = -1;
  ProjectCheck report;

  bool automated(ParamRef ref) const { return active[ParamStore::index(ref)]; }
  float value(const ControlPosition& pos, ParamRef ref) const { return automated(ref) ? pos.get(ref) : s.param(ref); }
  Finding& add(Level level, std::string code, std::string title, std::string action, Page page, CheckLocation at = {}) {
    return report.findings.emplace_back(
        Finding{level, std::move(code), std::move(title), std::move(action), page, std::move(at)});
  }
  bool first(int& number) {
    if (number) {
      ++report.findings[number - 1].count;
      return false;
    }
    number = static_cast<int>(report.findings.size()) + 1;
    return true;
  }
  CheckLocation location(int index, double row, int track = -1, int firstRow = -1) const {
    CheckLocation at;
    at.track = track;
    if (index >= 0) {
      at.pattern = song.patterns[index].id;
      at.row = row;
      if (firstRow < 0) firstRow = patterns[index].first;
      if (firstRow < 0) return at;
      at.absolute = firstRow + row;
    } else {
      at.globalLane = true;
      at.absolute = row;
      firstRow = std::clamp(static_cast<int>(row), 0, time.count() - 1);
    }
    auto& current = time.rows[firstRow];
    at.order = current.order;
    at.repeat = current.repeat;
    return at;
  }

  void pads() {
    for (int tr = 0; tr < song.trackCount(); ++tr) {
      auto type = s.track(tr).engine;
      if (type != EngineType::Drum && type != EngineType::Sampler) continue;
      const int count = type == EngineType::Drum ? DrumEngine::kPads : 1;
      for (int pad = 0; pad < count; ++pad) {
        auto status = s.padStatus(tr, pad);
        if (status == Session::PadStatus::Empty || status == Session::PadStatus::Loading) continue;
        CheckLocation at;
        at.track = tr;
        at.pad = pad;
        at.file = s.track(tr).pads[pad].sample;
        if (status == Session::PadStatus::Failed)
          add(Level::Error, "pad_unavailable", "Cannot load pad " + std::to_string(pad + 1),
              s.padError(tr, pad) + " · Relink this sample in the instrument.", Page::Instrument, at);
        else if (type == EngineType::Sampler && s.padSample(tr, pad) && s.padSample(tr, pad)->frames < 4)
          add(Level::Error, "short_sample", "Sampler needs at least four frames", "Load a longer source.",
              Page::Instrument, at);
        else if (external(at.file))
          add(Level::Info, "external_pad", "Pad uses a file outside the project",
              "Collect media before moving the project to another computer.", Page::Instrument, at);
      }
    }
  }

  void lanes(const std::vector<Lane>& list, int index) {
    for (const auto& lane : list) {
      const auto ref = findControl(s, lane.target);
      auto at = location(index, lane.points.empty() ? 0. : lane.points.front().row, trackOf(lane.target));
      at.target = lane.target;
      if (ref) at.scope = ref->scope;
      if (!lane.enabled) {
        add(Level::Info, "disabled_lane", "Automation is bypassed",
            "The points are preserved. Check the device and target before enabling this lane.", Page::Automation, at);
        continue;
      }
      if (lane.points.empty()) {
        add(Level::Info, "empty_lane", "Automation has no points", "Add a point or remove the unused lane.",
            Page::Automation, at);
        continue;
      }
      if (!ref) {
        add(Level::Error, "missing_control", "Automation target is unavailable",
            "Choose a control on the current device, restore the original device or bypass this lane.",
            Page::Automation, at);
        continue;
      }
      const auto* info = s.paramInfo(*ref);
      if (ref->isMidiOutput()) {
        const auto& route = song.midiOut.tracks[ref->scope];
        if (!route.channel || !route.cc[ref->index - kMidiOutBase])
          add(Level::Warning, "output_unassigned", "Output automation has no destination",
              "Use Ctrl+O to select an output channel and assign a CC under Knobs.", Page::Automation, at);
      }
      int count = 0;
      for (const auto& point : lane.points) {
        const auto clamped = clampValue(*info, point.value);
        if (clamped == point.value) continue;
        if (!first(count)) continue;
        auto bad = location(index, point.row, at.track);
        bad.target = lane.target;
        bad.scope = at.scope;
        add(Level::Error, "value_clipped", "Automation value falls outside the control",
            "Playback uses " + formatValue(*info, clamped) + ". Set a valid value or retarget the lane.",
            Page::Automation, bad);
      }
      const int end = index < 0 ? time.count() : song.patterns[index].rows;
      if (lane.points.front().row >= end)
        add(Level::Warning, "lane_after_end", "The first point is on the end boundary",
            "Move it earlier so playback reaches the lane.", Page::Automation, at);
    }
  }

  void sourceNotes() {
    for (int row = 0; row < time.count(); row = time.rows[row].end) {
      const auto& here = time.rows[row];
      const auto& p = song.patterns[here.pattern];
      const int transpose = song.order[here.order].transpose;
      patterns[here.pattern].starts.push_back(row);
      for (int i = 0; i < static_cast<int>(p.notes.size()); ++i) {
        const auto& n = p.notes[i];
        if (n.note < 0) continue;
        auto& events = patterns[here.pattern].events[n.track];
        if (!passesChance(song.seed, row, n)) {
          if (!events.skipped++) events.chanceIndex = i;
          continue;
        }
        int key = n.note + transpose;
        if ((key < 0 || key > 127) && first(events.transpose)) {
          auto at = location(here.pattern, n.row + n.delay, n.track, row);
          at.pitch = n.note;
          at.source = i;
          add(Level::Warning, "transpose_range", "Section transpose skips notes",
              "First skipped pitch would be " + std::to_string(key) +
                  ". Edit the section transpose or move the source note.",
              Page::Arrange, at);
        }
      }
    }
  }

  void route(const ControlPosition& pos, int64_t frame, Events& issues, const CheckLocation& at) {
    if (!routeCurves.empty() && routeFrame != frame) {
      routeFrame = frame;
      for (auto ref : routeCurves) controls[ref.scope][ref.index] = pos.get(ref);
      routing.prepare(controls, s.trackCount());
    }
    const auto& path = routing.track(at.track);
    if (path.sends) return;
    auto dest = at;
    dest.scope = at.track;
    if (controls[at.track][kMute] >= .5f) {
      if (first(issues.mute)) {
        dest.target = scopeKey(at.track) + ".mute";
        add(Level::Info, "track_muted", "Track muted when playback events start",
            "Check this strip's mute setting and its automation.", Page::Mixer, dest);
      }
    } else if (!path.audible) {
      if (first(issues.solo))
        add(Level::Info, "solo_excluded", "Other solos exclude this track",
            "Review solo buttons on both tracks and groups.", Page::Mixer, dest);
    } else if (path.to && first(issues.group)) {
      dest.scope = kFirstGroup + path.to - 1;
      dest.target = scopeKey(dest.scope) + ".mute";
      add(Level::Info, "group_muted", "The destination group is muted",
          "Check the group mute, routing and automation. Member meters can still move.", Page::Mixer, dest);
    }
  }

  void checkEngine(const ControlPosition& pos, Events& issues, const CheckLocation& at) {
    const int tr = at.track;
    const auto& track = s.track(tr);
    const auto& external = song.midiOut.tracks[tr];
    const int externalPitch = at.pitch + external.transpose;
    if (external.channel && (externalPitch < 0 || externalPitch > 127) && first(issues.externalPitch))
      add(Level::Warning, "output_pitch", "MIDI output skips a pitch outside 0–127",
          "Check output transpose in Ctrl+O. First skipped pitch would be " + std::to_string(externalPitch) + ".",
          Page::Tracks, at);
    if (track.engine == EngineType::None) {
      if (external.channel) {
        if (first(issues.engine))
          add(Level::Info, "external_instrument", "Notes use an external MIDI destination",
              "Use Ctrl+O to connect. Record the hardware return to audio before offline export.", Page::Tracks, at);
      } else if (first(issues.engine))
        add(Level::Warning, "no_instrument", "Notes on a track without an instrument",
            "Choose an instrument on Tracks. Audio clips on this track remain available.", Page::Tracks, at);
    } else if (track.engine == EngineType::Fm && !track.hasVoice) {
      if (first(issues.engine))
        add(Level::Warning, "no_fm_patch", "FM track has no selected patch",
            "Choose a patch in the instrument browser.", Page::Instrument, at);
    } else if (track.engine == EngineType::Sampler) {
      if (s.padStatus(tr, 0) == Session::PadStatus::Empty && first(issues.pad))
        add(Level::Warning, "sampler_empty", "Sampler has no source",
            "Load a file on this instrument or record to this track from R.", Page::Instrument, at);
      const int low = static_cast<int>(std::lround(value(pos, engineParamRef(tr, SamplerEngine::kLowKey))));
      const int high = static_cast<int>(std::lround(value(pos, engineParamRef(tr, SamplerEngine::kHighKey))));
      if ((at.pitch < low || at.pitch > high) && first(issues.zone))
        add(Level::Warning, "key_range", "Notes fall outside the sampler key range",
            "Pitch " + std::to_string(at.pitch) + " is outside " + std::to_string(low) + "–" + std::to_string(high) +
                ". Check the key limits and section transpose.",
            Page::Instrument, at);
    } else if (track.engine == EngineType::Drum) {
      int match = -1;
      for (int pad = 0; pad < DrumEngine::kPads; ++pad) {
        const auto ref = engineParamRef(tr, DrumEngine::param(pad, DrumEngine::kNote));
        if (std::lround(value(pos, ref)) != at.pitch) continue;
        match = pad;
        if (s.padStatus(tr, pad) != Session::PadStatus::Empty) return;
      }
      if (match < 0) {
        if (first(issues.unmapped))
          add(Level::Warning, "drum_unmapped", "Notes miss every drum pad",
              "Map a pad to pitch " + std::to_string(at.pitch) + " or edit the note and section transpose.",
              Page::Instrument, at);
      } else if (first(issues.pad)) {
        auto dest = at;
        dest.pad = match;
        add(Level::Warning, "drum_empty", "Notes trigger only empty pads",
            "Load a sample on pad " + std::to_string(match + 1) + " or use a mapped note.", Page::Instrument, dest);
      }
    }
  }

  void events() {
    PlaybackKeys keys;
    int global = 0;
    for (const auto& event : time.events) {
      keys.visit(time, event);
      if (!event.velocity) continue;
      const int tr = event.track;
      ++report.attacks[tr];
      while (global + 1 < time.count() && time.rows[global + 1].frame <= event.frame) ++global;
      const auto& here = time.rows[global];
      const auto& next = time.rows[global + 1];
      auto row =
          here.row + static_cast<double>(event.frame - here.frame) / static_cast<double>(next.frame - here.frame);
      auto& issues = patterns[here.pattern].events[tr];
      ++issues.attacks;
      auto at = location(here.pattern, row, tr, here.first);
      at.pitch = event.note;
      at.source = event.source;
      ControlPosition pos{s, time, here, at.absolute};
      checkEngine(pos, issues, at);
      route(pos, event.frame, issues, at);
      auto& check = voices[tr];
      const auto& poly = check.poly;
      if (!poly.current) continue;
      int capacity = poly.current;
      if (!check.fixed) {
        if (poly.voices) capacity = static_cast<int>(std::lround(value(pos, *poly.voices)));
        if (poly.mono && value(pos, *poly.mono) >= .5f) capacity = 1;
      }
      int held = keys.active[tr];
      if (held > capacity) {
        ++check.missing;
        if (held - capacity > check.need - check.capacity) {
          check.need = held;
          check.capacity = capacity;
          check.at = at;
        }
      }
    }
  }

  void clips() {
    PatternCheck linear;
    linear.clips.resize(song.clips.size());
    linear.starts = {-1};
    for (const auto& region : time.regions) {
      ++report.clips[region.track];
      const auto& here = time.rows[time.rowIndex(region.start)];
      auto& p = patterns[here.pattern];
      ++(region.songClip ? linear : p).clips.at(region.index);
      auto at = location(here.pattern, time.rowAt(region.start) - here.first, region.track, here.first);
      at.clip = region.index;
      at.songClip = region.songClip;
      ControlPosition pos{s, time, here, at.absolute};
      route(pos, region.start, p.events[region.track], at);
    }
    // One finding a file, counted: a chopped vocal can be a hundred clips.
    std::map<std::string, int> outside;
    std::map<std::pair<std::string, long>, int> fast;
    for (int i = -1; i < static_cast<int>(patterns.size()); ++i) {
      const auto& clips = i < 0 ? song.clips : song.patterns[i].clips;
      const auto& checked = i < 0 ? linear : patterns[i];
      for (int j = 0; j < static_cast<int>(clips.size()); ++j) {
        const auto& c = clips[j];
        auto at = location(i, c.row, c.track);
        at.clip = j;
        at.songClip = i < 0;
        at.file = c.file;
        auto sample = s.clipSample(c.file);
        if (!sample) {
          auto error = s.clipError(c.file);
          bool pending = report.loading && error.empty();
          if (!pending) {
            const auto action = std::string("Check the source file or choose a replacement.");
            add(Level::Error, "clip_unavailable", "Cannot load clip " + std::to_string(j + 1),
                error.empty() ? action : error + " · " + action, Page::Clips, at);
          }
          continue;
        }
        if (external(at.file) && first(outside[at.file]))
          add(Level::Info, "external_clip", "Clip uses a file outside the project",
              "Collect media before moving the project to another computer.", Page::Clips, at);
        if (const auto speed = wrongClipSpeed(s, c)) {
          char text[96];
          std::snprintf(text, sizeof text, "Clip plays %.2f times as fast as it was recorded", *speed);
          if (auto& seen = fast[{c.file, std::lround(*speed * 100)}]; first(seen))
            add(Level::Warning, "clip_speed", text,
              "Its beats don't match its tempo from this offset on. Count the beats of the part it plays, or place it with the loop operation, offset and seconds.",
              Page::Clips, at);
        }
        const int missed = static_cast<int>(checked.starts.size()) - checked.clips[j];
        if (missed <= 0) continue;
        // A trim can be empty at only one of several arrangement tempos.
        // Find that occurrence, leaving other linked uses alone.
        for (int firstRow : checked.starts) {
          if (firstRow < 0) break;
          if (clipRegion(time, firstRow, c, sample)) continue;
          at.absolute = firstRow + c.row;
          at.order = time.rows[firstRow].order;
          at.repeat = time.rows[firstRow].repeat;
          break;
        }
        auto& issue =
            add(Level::Warning, "empty_window", "Clip has no playable window at this tempo",
                "Check the source offset, hidden trim and length. A different section tempo can change what fits.",
                Page::Clips, at);
        issue.count = missed;
      }
    }
  }

  void summarize() {
    for (int i = 0; i < static_cast<int>(patterns.size()); ++i) {
      for (int tr = 0; tr < song.trackCount(); ++tr) {
        const auto& e = patterns[i].events[tr];
        if (e.skipped && !e.attacks && !e.transpose) {
          const auto& note = song.patterns[i].notes[e.chanceIndex];
          auto at = location(i, note.row + note.delay, tr);
          at.pitch = note.note;
          at.source = e.chanceIndex;
          add(Level::Info, "chance_silent", "Chance skips every note on this track in this pattern",
              "Check chance or change the song seed. The same arrangement makes the same choices.", Page::Tracker, at)
              .count = e.skipped;
        }
      }
    }
    for (const auto& v : voices) {
      if (!v.missing) continue;
      const bool fit = v.fixed && v.poly.voices && v.need <= v.poly.maximum;
      const std::string advice = fit        ? "Increase polyphony on this instrument."
                                 : !v.fixed ? "Check voice count and mono automation or shorten overlapping gates."
                                            : "Try a more polyphonic instrument, shorten gates or remove some tones.";
      auto& item = add(Level::Warning, "voice_limit",
                       std::to_string(v.need) + " held keys exceed " + std::to_string(v.capacity) +
                           (v.capacity == 1 ? " voice" : " voices"),
                       "Some notes may be stolen. " + advice, Page::Tracker, v.at);
      item.need = v.need;
      item.capacity = v.capacity;
      item.canFit = fit;
      item.count = v.missing;
    }
    if (std::accumulate(report.attacks.begin(), report.attacks.end(), 0) == 0 &&
        std::accumulate(report.clips.begin(), report.clips.end(), 0) == 0 && !report.loading) {
      if (!song.harmony.draft.empty())
        add(Level::Info, "draft_only", "The chord draft is outside tracker playback",
            "Audition in Chords and use N to add the draft as a new section.", Page::Chords);
      else
        add(Level::Info, "no_events", "No arranged note attacks or playable clips",
            "Add tracker notes, write a chord draft or place audio clips in an arranged pattern.", Page::Tracker);
    }
  }
};

json describe(const Finding& f) {
  const auto& a = f.at;
  json where = json::object();
  if (a.track >= 0) where["track"] = a.track + 1;
  if (a.scope >= 0) where["scope"] = scopeKey(a.scope);
  if (a.pad >= 0) where["pad"] = a.pad + 1;
  if (a.clip >= 0) {
    where["clip"] = a.clip;
    where["clip_scope"] = a.songClip ? "song" : "pattern";
  }
  if (a.pitch >= 0) where["pitch"] = a.pitch;
  if (a.source >= 0) where["note_index"] = a.source;
  if (a.order >= 0) where["order"] = a.order;
  if (a.repeat >= 0) where["repeat"] = a.repeat;
  if (a.row >= 0) where["local_row"] = a.row;
  if (a.absolute >= 0) where["row"] = a.absolute;
  if (!a.pattern.empty()) where["pattern"] = a.pattern;
  if (!a.target.empty()) where["target"] = a.target;
  if (!a.file.empty()) where["file"] = a.file;
  if (f.page == Page::Automation) where["lane"] = a.globalLane ? "song" : "pattern";
  json item = {{"level", severityName(f.level)},
               {"code", f.code},
               {"title", f.title},
               {"action", f.action},
               {"page", checkPageName(f.page)},
               {"location", std::move(where)},
               {"count", f.count}};
  if (f.need) {
    item["held_keys"] = f.need;
    item["voices"] = f.capacity;
    item["can_fit"] = f.canFit;
  }
  return item;
}
}  // namespace

const char* severityName(Severity level) {
  switch (level) {
    case Severity::Error:
      return "error";
    case Severity::Warning:
      return "warning";
    case Severity::Info:
      return "info";
  }
  return "";
}
const char* checkPageName(CheckPage page) {
  switch (page) {
    case CheckPage::Tracker:
      return "Tracker";
    case CheckPage::Arrange:
      return "Arrange";
    case CheckPage::Chords:
      return "Chords";
    case CheckPage::Mixer:
      return "Mixer";
    case CheckPage::Instrument:
      return "Instrument";
    case CheckPage::Tracks:
      return "Tracks";
    case CheckPage::Clips:
      return "Clips";
    case CheckPage::Automation:
      return "Automation";
    case CheckPage::Library:
      return "Library";
  }
  return "";
}

ProjectCheck checkProject(const Session& session) {
  auto t = session.timeline(session.song());
  return Inspector(session, *t).run();
}

nlohmann::json checkReport(const Session& session, const CheckFilter& filter) {
  if (filter.offset < 0 || filter.limit < 1 || filter.limit > 1024)
    throw std::invalid_argument("Offset must be non-negative and limit in 1..1024");
  if (filter.track != -1) requireTrack(filter.track, session.trackCount());
  if (!filter.pattern.empty() && session.song().index(filter.pattern) < 0)
    throw std::invalid_argument("Unknown pattern " + filter.pattern);
  auto result = checkProject(session);
  json list = json::array(), summary = json::object(), profiles = json::array();
  for (int i = 0; i < 3; ++i) summary[severityName(static_cast<Severity>(i))] = result.counts[i];
  for (int i = 0; i < session.trackCount(); ++i)
    profiles.push_back({{"track", i + 1}, {"attacks", result.attacks[i]}, {"clips", result.clips[i]}});
  int total = 0;
  for (const auto& item : result.findings) {
    if (item.level > filter.through || (filter.track >= 0 && item.at.track != filter.track) ||
        (!filter.pattern.empty() && filter.pattern != item.at.pattern) ||
        (!filter.code.empty() && filter.code != item.code))
      continue;
    if (total++ < filter.offset || static_cast<int>(list.size()) >= filter.limit) continue;
    list.push_back(describe(item));
  }
  int next = filter.offset + static_cast<int>(list.size());
  return {{"revision", session.revision()}, {"written", false},
          {"loading", result.loading},      {"counts", std::move(summary)},
          {"tracks", std::move(profiles)},  {"total", total},
          {"offset", filter.offset},        {"next", next < total ? json(next) : json(nullptr)},
          {"findings", std::move(list)}};
}
}  // namespace ion
