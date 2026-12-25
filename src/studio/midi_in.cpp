#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>

#include "project/session.h"
#include "studio/expression.h"
#include "studio/midi_file.h"

namespace ion {
void MidiReport::warn(const std::string& message) {
  if (warnings.size() < 64 && std::find(warnings.begin(), warnings.end(), message) == warnings.end())
    warnings.push_back(message);
}

namespace {
void require(bool ok, const std::string& message) {
  if (!ok) throw std::invalid_argument(message);
}

// MIDI track names can be from a legacy codepage. Keep valid UTF-8 while
// removing terminal controls, invalid sequences and partial final characters.
std::string label(std::string_view text, std::size_t limit = 96) {
  std::string out;
  for (std::size_t i = 0; i < text.size() && out.size() < limit;) {
    auto b = static_cast<unsigned char>(text[i]);
    if (b < 32 || b == 127) {
      ++i;
      continue;
    }
    if (b < 128) {
      out.push_back(static_cast<char>(b));
      ++i;
      continue;
    }
    std::size_t n = b >= 194 && b <= 223 ? 2 : b >= 224 && b <= 239 ? 3 : b >= 240 && b <= 244 ? 4 : 0;
    bool valid = n && i + n <= text.size();
    for (std::size_t j = 1; valid && j < n; ++j) valid = (static_cast<unsigned char>(text[i + j]) & 0xc0) == 0x80;
    if (valid) {
      auto b2 = static_cast<unsigned char>(text[i + 1]);
      valid =
          !(b == 224 && b2 < 160) && !(b == 237 && b2 >= 160) && !(b == 240 && b2 < 144) && !(b == 244 && b2 >= 144);
    }
    if (!valid) {
      out += '?';
      ++i;
      continue;
    }
    if (out.size() + n > limit) break;
    out += text.substr(i, n);
    i += n;
  }
  return out;
}

struct Grid {
  std::vector<int> patterns;      // pattern index at each row
  std::vector<int> local;         // row inside the pattern
  std::vector<double> positions;  // swing-adjusted boundaries in straight rows
  double perTick = 0;
  int start = 0;
  double row(uint64_t tick) const {
    const double straight = static_cast<double>(tick) * perTick;
    if (straight >= positions.back()) return positions.back();
    const auto it = std::upper_bound(positions.begin(), positions.end(), straight);
    const auto i = static_cast<std::size_t>(it - positions.begin() - 1);
    return static_cast<double>(i) + (straight - positions[i]) / (positions[i + 1] - positions[i]);
  }
};

Grid makeGrid(Song& song, const smf::Sequence& file, const MidiInOptions& options, MidiReport& result) {
  const bool fresh = !options.append && song.patterns == Song{}.patterns && song.order == Song{}.order &&
                     song.lanes.empty() && song.clips.empty() && song.swing == 0 &&
                     std::none_of(song.cues.begin(), song.cues.end(), [](const Cue& c) { return c.row >= 0; });
  const int grid = options.rowsPerBeat ? options.rowsPerBeat : song.rowsPerBeat;
  require(grid >= 1 && grid <= 24, "MIDI grid must be 1..24 rows per beat");
  require(fresh || grid == song.rowsPerBeat, "Use the current rows per beat when appending MIDI");
  require(options.patternRows >= 0 && options.patternRows <= kMaxRows, "MIDI pattern length must be 1..512 rows");
  require(file.ppq >= 1 && file.ppq <= 32767, "Invalid MIDI division");
  if (fresh) {
    song.patterns.clear();
    song.order.clear();
    song.rowsPerBeat = grid;
  }
  if (!file.meters.empty()) {
    const auto& sig = file.meters.front();
    if (!sig.tick && sig.denominator == 4 && sig.numerator >= 1 && sig.numerator <= 16) {
      if (fresh)
        song.beatsPerBar = sig.numerator;
      else if (sig.numerator != song.beatsPerBar)
        result.warn("Kept existing project meter");
    } else
      result.warn("Kept project meter for unsupported MIDI time signature");
    if (file.meters.size() > 1) result.warn("Later time signatures do not change the project meter");
  }
  Grid out;
  out.start = song.totalRows();
  out.perTick = static_cast<double>(grid) / file.ppq;
  require(file.length <= static_cast<uint64_t>(kMaxSongRows) * file.ppq / grid, "MIDI duration exceeds the song limit");
  const auto ticks = file.length * grid;
  int rows = std::max(1, static_cast<int>((ticks + file.ppq - 1) / file.ppq));
  uint64_t last = 0;
  for (const auto& event : file.events) {
    require(event.tick >= last && event.tick <= file.length && event.msg.status >= 0x80 && event.msg.status < 0xf0 &&
                event.msg.data1 <= 127 && event.msg.data2 <= 127,
            "Invalid MIDI event or event order");
    last = event.tick;
    if (event.msg.type() == 0x90 && event.msg.data2 && event.tick * grid >= static_cast<uint64_t>(rows) * file.ppq)
      ++rows;
  }
  require(out.start + rows <= kMaxSongRows, "Appending MIDI exceeds the song length limit");
  result.firstOrder = static_cast<int>(song.order.size());
  result.rows = rows;
  std::map<int, double> tempos;
  tempos[0] = 120;
  std::map<int, std::string> labels;
  std::set<int> cuts{0, rows};
  auto boundary = [&](uint64_t tick) {
    require(tick <= file.length, "MIDI metadata past the end of the file");
    const double exact = static_cast<double>(tick) * out.perTick;
    if (std::abs(exact - std::round(exact)) > 1e-6)
      result.warn("Rounded tempo or marker positions to the nearest tracker row");
    return static_cast<int>(std::lround(exact));
  };
  for (const auto& tm : file.tempos) {
    int at = boundary(tm.tick);
    if (at >= rows) continue;
    require(tm.micros > 0, "Invalid MIDI tempo");
    const double bpm = 60e6 / tm.micros;
    require(bpm >= 20 && bpm <= 400, "MIDI tempos must be between 20 and 400 BPM");
    tempos[at] = bpm;
  }
  if (fresh) song.bpm = tempos.at(0);
  double prev = -1;
  for (auto [at, bpm] : tempos) {
    if (prev != bpm) cuts.insert(at);
    prev = bpm;
  }
  for (const auto& marker : file.markers) {
    const int at = boundary(marker.tick);
    if (at < rows) {
      labels[at] = label(marker.label);
      cuts.insert(at);
    }
  }
  const int available = kMaxPatterns - static_cast<int>(song.patterns.size());
  require(available > 0, "Remove unused patterns before importing MIDI");
  const int bar = grid * song.beatsPerBar;
  const int defaultRows = std::max(4 * bar, ((rows + available * bar - 1) / (available * bar)) * bar);
  int per = options.patternRows ? options.patternRows : std::min(kMaxRows, defaultRows);
  auto blocks = [&] {
    int count = 0;
    for (auto next = std::next(cuts.begin()); next != cuts.end(); ++next)
      count += (*next - *std::prev(next) + per - 1) / per;
    return count;
  };
  if (!options.patternRows && blocks() > available) per = kMaxRows;
  require(blocks() <= available,
          "MIDI needs too many patterns. Increase pattern rows or simplify the tempo and marker map");
  for (int start = 0; start < rows;) {
    const int end = std::min(start + per, *cuts.upper_bound(start));
    Pattern p;
    p.id = song.newId();
    p.name = labels.count(start) && !labels[start].empty() ? labels[start] : "MIDI " + p.id;
    p.rows = end - start;
    const auto bpm = std::prev(tempos.upper_bound(start))->second;
    const auto id = static_cast<int>(song.patterns.size());
    for (int j = 0; j < p.rows; ++j) {
      out.patterns.push_back(id);
      out.local.push_back(j);
      out.positions.push_back(start + j + (j % 2 ? song.swing : 0.0));
    }
    song.order.push_back({p.id, labels[start], 1, 0, std::abs(song.bpm - bpm) < 0.0001 ? 0 : bpm});
    song.patterns.push_back(std::move(p));
    start = end;
    ++result.patterns;
  }
  out.positions.push_back(rows);
  for (const auto& marker : file.cuePoints) {
    require(marker.tick <= file.length, "MIDI cue past the end of the file");
    if (song.cues.size() >= kMaxCues) {
      result.warn("Cue list full · omitted additional MIDI cue points");
      break;
    }
    auto title = label(marker.label);
    if (title.find_first_not_of(' ') == std::string::npos) continue;
    const double pos = out.row(marker.tick);
    const int at = static_cast<int>(std::lround(pos));
    if (std::abs(pos - at) > 1e-6 || at >= rows) result.warn("Rounded MIDI cues to the nearest available row");
    song.cues.push_back({newCueId(song), std::move(title), "marker", out.start + std::clamp(at, 0, rows - 1)});
  }
  return out;
}

std::array<int, 16> assignments(const Session& session, Song& song, const smf::Sequence& file,
                                const MidiInOptions& options, MidiReport& result) {
  require(options.channel >= -1 && options.channel < 16 && options.track >= -1 && options.track < kTrackCount,
          "Invalid source channel or target track");
  std::map<int, std::string> channels;
  std::array<bool, 16> hasNotes{}, mappedWheel{};
  if (options.controllers)
    for (const auto& entry : session.ccMappings()) {
      const auto& map = entry.mapping;
      if (map.cc != 1 || !session.paramInfo(map.target)) continue;
      if (map.channel == kAnyChannel)
        mappedWheel.fill(true);
      else if (map.channel < 16)
        mappedWheel[map.channel] = true;
    }
  for (const auto& e : file.events) {
    const int ch = e.msg.channel();
    if (options.channel >= 0 && ch != options.channel) continue;
    const bool note = e.msg.type() == 0x90 && e.msg.data2 > 0;
    if (note) hasNotes[ch] = true;
    const auto input = expressionEvent(e.msg);
    if (note || (options.expression && input && !(input->param == kMidiWheel && mappedWheel[ch]))) {
      if (e.track >= 0 && static_cast<std::size_t>(e.track) < file.tracks.size())
        channels.try_emplace(ch, label(file.tracks[e.track], 48));
      else
        channels.try_emplace(ch);
    }
  }
  require(channels.size() <= kTrackCount, "More than eight MIDI channels with notes or expression. Select one channel");
  require(options.channel < 0 || !channels.empty() || options.controllers,
          "No notes or expression on this MIDI channel");
  require(options.track < 0 || channels.size() <= 1, "Select one source channel before choosing a target track");
  std::array<int, 16> map;
  map.fill(-1);
  std::set<int> used;
  // Reserve matching channels before assigning unmatched channels. Never move
  // a user's configured instrument onto a different input channel.
  for (auto& [ch, name] : channels) {
    if (options.track >= 0) {
      map[ch] = options.track;
      break;
    }
    for (int t = 0; t < kTrackCount; ++t) {
      if (session.track(t).channel != ch) continue;
      map[ch] = t;
      if (session.track(t).engine != EngineType::None) break;
    }
    if (map[ch] >= 0) used.insert(map[ch]);
  }
  for (auto& [ch, name] : channels) {
    if (map[ch] < 0) {
      for (int t = 0; t < kTrackCount; ++t)
        if (session.track(t).engine == EngineType::None && !used.contains(t)) {
          map[ch] = t;
          break;
        }
    }
    const int t = map[ch];
    require(t >= 0, "No free strip for MIDI channel " + std::to_string(ch + 1) +
                        ". Select a channel and destination explicitly");
    used.insert(t);
    result.routes.push_back(
        {ch, t, 0, hasNotes[ch] && options.instruments && session.track(t).engine == EngineType::None});
    if (song.names[t].empty()) song.names[t] = name.empty() ? "MIDI " + std::to_string(ch + 1) : name;
  }
  return map;
}

void transfer(Session& session, Song& song, const smf::Sequence& file, const MidiInOptions& options, const Grid& grid,
              const std::array<int, 16>& tracks, MidiReport& report) {
  struct Key {
    int velocity = 0;
    uint64_t tick = 0;
    bool released = false;
  };
  std::array<std::array<Key, 128>, 16> active{};
  std::array<bool, 16> pedal{};
  std::array<int, 16> counts{};
  auto release = [&](int ch, int note, double end) {
    auto& key = active[ch][note];
    if (!key.velocity) return;
    const double start = grid.row(key.tick);
    const auto i = static_cast<std::size_t>(start);
    require(i < grid.patterns.size(), "Note at end of MIDI file outside the grid");
    const double gate = std::clamp(end - start, 0.001, static_cast<double>(kMaxRows));
    if (end - start > kMaxRows) report.warn("Shortened a note longer than 512 rows");
    auto& p = song.patterns[grid.patterns[i]];
    p.notes.push_back({grid.local[i], tracks[ch], note, key.velocity, gate, start - std::floor(start)});
    require(++report.notes <= 1000000, "Too many MIDI notes");
    ++counts[ch];
    key = {};
  };
  const auto mappings = session.ccMappings();
  auto point = [&](ParamRef target, double row, float value) {
    const std::string key = session.paramKey(target);
    auto it = std::find_if(song.lanes.begin(), song.lanes.end(), [&](const Lane& l) { return l.target == key; });
    if (it == song.lanes.end()) {
      require(song.lanes.size() < kMaxLanes, "MIDI controller data exceeds available song lanes");
      it = song.lanes.insert(it, Lane{key, {}});
    }
    if (!it->enabled) report.warn("Imported control on a bypassed lane: " + key);
    require(++report.controls <= 1000000, "Too many MIDI controller events");
    const double at = grid.start + row;
    if (!it->points.empty() && it->points.back().row == at) {
      if (at == grid.start && grid.start) report.warn("Replaced an automation point on the import boundary");
      it->points.back() = {at, value, Shape::Hold};
    } else
      it->points.push_back({at, value, Shape::Hold});
  };
  auto capture = [&](int ch, const MidiMessage& m, double row) {
    bool mapped = false;
    for (const auto& entry : mappings) {
      const auto& map = entry.mapping;
      if (m.data1 != map.cc || (map.channel != kAnyChannel && map.channel != ch)) continue;
      const ParamInfo* pi = session.paramInfo(map.target);
      if (!pi) continue;
      const float value = pi->curve == Curve::Toggle
                              ? (m.data2 >= 64 ? 1.f : 0.f)
                              : fromNormalized(*pi, map.lo + (map.hi - map.lo) * static_cast<float>(m.data2) / 127.f);
      point(map.target, row, value);
      mapped = true;
    }
    return mapped;
  };
  for (const auto& e : file.events) {
    const auto m = e.msg;
    const int ch = m.channel();
    if (options.channel >= 0 && ch != options.channel) continue;
    const double at = grid.row(e.tick);
    if (m.type() == 0xb0 && options.controllers && capture(ch, m, at)) continue;
    if (auto input = expressionEvent(m)) {
      if (options.expression && tracks[ch] >= 0) {
        point(expressionRef(tracks[ch], input->param), at, static_cast<float>(input->value));
        if (input->param == kMidiBend) ++report.bends;
        if (input->param == kMidiPressure) ++report.pressure;
      } else
        report.warn("Skipped MIDI expression");
      continue;
    }
    auto& k = active[ch][m.data1];
    if (m.type() == 0x90 && m.data2) {
      if (k.velocity && k.tick == e.tick)
        report.warn("Combined duplicate simultaneous notes");
      else
        release(ch, m.data1, at);
      k = {m.data2, e.tick, false};
    } else if (m.type() == 0x80 || m.type() == 0x90) {
      if (pedal[ch])
        k.released = true;
      else
        release(ch, m.data1, at);
    } else if (m.type() == 0xb0) {
      if (m.data1 == 64) {
        pedal[ch] = m.data2 >= 64;
        if (!pedal[ch])
          for (int n = 0; n < 128; ++n)
            if (active[ch][n].released) release(ch, n, at);
      } else if (m.data1 == 120 || m.data1 == 123) {
        for (int n = 0; n < 128; ++n) release(ch, n, at);
      } else
        report.warn("Skipped CC data without an enabled matching project assignment");
    } else
      report.warn("Program changes and polyphonic key pressure are omitted");
  }
  for (int ch = 0; ch < 16; ++ch)
    for (int n = 0; n < 128; ++n)
      if (active[ch][n].velocity) {
        release(ch, n, report.rows);
        report.warn("Closed held notes at the end of the file");
      }
  for (auto& route : report.routes) route.notes = counts[route.channel];
  // Keep every tick when possible. A dense high-resolution source can
  // otherwise reject an entire take. Only reduce its new expression
  // points, and never remove a point before the append boundary.
  const auto capacity = expressionCapacity(grid.start + report.rows);
  for (auto& lane : song.lanes) {
    auto& data = lane.points;
    if (!expressionKey(lane.target) || data.size() <= capacity) continue;
    auto first =
        std::lower_bound(data.begin(), data.end(), grid.start, [](const Point& p, int at) { return p.row < at; });
    const auto keep = static_cast<std::size_t>(first - data.begin());
    require(keep + 2 <= capacity, "Expression lane full. Use --no-expression or thin the destination lane");
    const auto span = data.size() - keep - 1;
    const auto slots = capacity - keep - 1;
    for (std::size_t i = 1; i <= slots; ++i) {
      const auto index = static_cast<std::size_t>(static_cast<uint64_t>(span) * i / slots);
      data[keep + i] = data[keep + index];
    }
    data.resize(capacity);
    report.warn("Reduced dense expression to fit the lane: " + lane.target);
  }
}
}  // namespace

MidiReport importMidi(Session& session, const smf::Sequence& file, const MidiInOptions& options) {
  require(!session.take() && !session.review(), "Finish the recording before importing MIDI");
  auto song = session.song();
  MidiReport report;
  const auto grid = makeGrid(song, file, options, report);
  const auto tracks = assignments(session, song, file, options, report);
  transfer(session, song, file, options, grid, tracks, report);
  if (!report.notes && !report.controls) report.warn("No notes or controls. Imported timing only");
  std::string error;
  if (!session.setSong(std::move(song), "Import MIDI", error)) throw std::invalid_argument(error);
  for (const auto& r : report.routes) {
    if (options.track < 0 && session.track(r.track).engine == EngineType::None && (r.installed || !r.notes))
      session.setChannel(r.track, r.channel);
    if (!r.installed) continue;
    session.setEngine(r.track, EngineType::Plaits);
    if (auto ref = session.parseParamKey(scopeKey(r.track) + ".plaits.poly")) session.setParam(*ref, 8);
  }
  return report;
}

MidiReport importMidiFile(Session& session, const std::filesystem::path& path, const MidiInOptions& options) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  require(file.good(), "Cannot open MIDI file " + path.string());
  const auto bytes = file.tellg();
  require(bytes >= 14 && bytes <= 128 * 1024 * 1024, "MIDI file must be between 14 bytes and 128 MiB");
  std::vector<uint8_t> data(static_cast<std::size_t>(bytes));
  require(static_cast<bool>(file.seekg(0).read(reinterpret_cast<char*>(data.data()), bytes)), "Cannot read MIDI file");
  return importMidi(session, smf::readSequence(data), options);
}
}  // namespace ion
