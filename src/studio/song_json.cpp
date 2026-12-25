#include <limits>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "studio/song.h"

namespace ion {
namespace {
using json = nlohmann::json;

// The same field definitions read and write, with strict types and unknown-key
// diagnostics. A misspelled parameter in an agent edit mustn't vanish on save.
class Fields {
 public:
  Fields(json& j, bool reading, std::string path) : j_(j), read_(reading), path_(std::move(path)) {
    if (read_ && !j.is_object()) fail("expected an object");
    if (!read_) j = json::object();
  }
  [[noreturn]] void fail(const std::string& reason) const { throw std::invalid_argument(path_ + ": " + reason); }
  template <class T>
  void field(const char* name, T& value, bool required = false) {
    if (!read_) {
      j_[name] = value;
      return;
    }
    if (!j_.contains(name)) {
      if (required) fail(std::string("missing ") + name);
      return;
    }
    auto& v = j_[name];
    if constexpr (std::is_same_v<T, int>) {
      if (!v.is_number_integer() || v.get<double>() < std::numeric_limits<int>::min() ||
          v.get<double>() > std::numeric_limits<int>::max())
        fail(std::string(name) + " must be an integer");
    } else if constexpr (std::is_floating_point_v<T>) {
      if (!v.is_number()) fail(std::string(name) + " must be a number");
    }
    try {
      v.get_to(value);
    } catch (const json::exception&) {
      fail(std::string("invalid ") + name);
    }
    j_.erase(name);
  }
  template <class T, class F>
  void list(const char* name, std::vector<T>& values, F fn, bool required = false) {
    if (read_) {
      if (!j_.contains(name) && !required) return;
      if (!j_.contains(name) || !j_[name].is_array()) fail(std::string(name) + " must be an array");
      values.clear();
      values.resize(j_[name].size());
    } else
      j_[name] = json::array();
    for (std::size_t i = 0; i < values.size(); ++i) {
      Fields child(j_[name][i], read_, path_ + "." + name + "[" + std::to_string(i) + "]");
      fn(child, values[i]);
      child.finish();
    }
    if (read_) j_.erase(name);
  }
  void track(int& t) {
    int number = t + 1;
    field("track", number, true);
    if (number < 1 || number > kMaxTracks) fail("track must be 1..256");
    t = number - 1;
  }
  void finish() {
    if (read_ && !j_.empty()) fail("unknown key " + j_.begin().key());
  }
  json& j_;
  bool read_;
  std::string path_;
};

void laneFields(Fields& f, Lane& l) {
  f.field("target", l.target, true);
  f.field("enabled", l.enabled);
  f.list(
      "points", l.points,
      [](Fields& p, Point& point) {
        p.field("row", point.row, true);
        p.field("value", point.value, true);
        std::string curve = point.shape == Shape::Hold ? "hold" : point.shape == Shape::Smooth ? "smooth" : "linear";
        p.field("curve", curve);
        if (curve == "hold")
          point.shape = Shape::Hold;
        else if (curve == "smooth")
          point.shape = Shape::Smooth;
        else if (curve != "linear")
          p.fail("curve must be linear, smooth or hold");
      },
      true);
}

void clipFields(Fields& a, Clip& c) {
  a.field("file", c.file, true);
  a.track(c.track);
  a.field("row", c.row, true);
  a.field("length", c.length, true);
  a.field("offset", c.offset);
  a.field("gain", c.gain);
  a.field("fade_in", c.fadeIn);
  a.field("fade_out", c.fadeOut);
  auto curve = [&](const char* key, FadeCurve& shape) {
    std::string name = fadeName(shape);
    if (a.read_ || shape != FadeCurve::Linear) a.field(key, name);
    shape = fadeCurve(name);
  };
  curve("fade_in_curve", c.inCurve);
  curve("fade_out_curve", c.outCurve);
  a.field("pitch", c.pitch);
  a.field("reverse", c.reverse);
  std::string mode = c.mode == ClipMode::Fit ? "fit" : c.mode == ClipMode::Loop ? "loop" : c.mode == ClipMode::Stretch ? "stretch" : "once";
  if (a.read_ || c.mode != ClipMode::Once) a.field("mode", mode);
  if (mode == "fit")
    c.mode = ClipMode::Fit;
  else if (mode == "loop")
    c.mode = ClipMode::Loop;
  else if (mode == "stretch")
    c.mode = ClipMode::Stretch;
  else if (mode != "once")
    a.fail("mode must be once, loop, fit or stretch");
  if (a.read_ || c.beats != 0) a.field("beats", c.beats);
  if (a.read_ || c.span != 0) a.field("span", c.span);
  if (a.read_ || c.trimIn != 0) a.field("trim_in", c.trimIn);
  if (a.read_ || c.trimOut != 0) a.field("trim_out", c.trimOut);
  if (a.read_ || c.carryIn != 0) a.field("carry_in", c.carryIn);
  if (a.read_ || c.carryOut != 0) a.field("carry_out", c.carryOut);
}

void patternFields(Fields& f, Pattern& p) {
  f.field("id", p.id, true);
  if (f.read_) p.name = "Pattern " + p.id;
  f.field("name", p.name);
  f.field("rows", p.rows);
  f.list("notes", p.notes, [](Fields& a, Note& n) {
    a.field("row", n.row, true);
    a.track(n.track);
    a.field("note", n.note, true);
    a.field("velocity", n.velocity);
    a.field("gate", n.gate);
    if (a.read_ || n.delay != 0) a.field("delay", n.delay);
    if (a.read_ || n.chance != 100) a.field("chance", n.chance);
    if (a.read_ || n.ratchet != 1) a.field("ratchet", n.ratchet);
  });
  f.list("automation", p.lanes, laneFields);
  f.list("clips", p.clips, clipFields);
}

void midiFields(json& j, bool read, MidiRouting& routes, int tracks) {
  Fields out(j, read, "song.midi_out");
  std::string clock = sendClockName(routes.clock);
  out.field("clock", clock);
  if (clock == "off")
    routes.clock = ClockSend::Off;
  else if (clock == "pulse")
    routes.clock = ClockSend::Pulse;
  else if (clock == "transport")
    routes.clock = ClockSend::Transport;
  else
    out.fail("clock must be off, pulse or transport");
  int delay = routes.delayMs;
  out.field("delay_ms", delay);
  if (delay < 0 || delay > 200) out.fail("delay_ms must be 0..200");
  routes.delayMs = static_cast<uint8_t>(delay);
  out.field("audition", routes.audition);
  for (int i = 0; i < tracks; ++i) {
    auto key = scopeKey(i);
    auto& route = routes.tracks[i];
    if (read ? !j.contains(key) : i >= kNewTracks && route == MidiRoute{}) continue;
    Fields f(j[key], read, "song.midi_out." + key);
    int channel = route.channel, program = route.program, transpose = route.transpose;
    bool expression = !route.notesOnly;
    f.field("channel", channel);
    f.field("program", program);
    f.field("transpose", transpose);
    f.field("thru", route.thru);
    f.field("expression", expression);
    if (channel < 0 || channel > 16) f.fail("channel must be 0..16");
    if (program < 0 || program > 128) f.fail("program must be 0..128");
    if (transpose < -48 || transpose > 48) f.fail("transpose must be -48..48");
    route.channel = static_cast<uint8_t>(channel);
    route.program = static_cast<uint8_t>(program);
    route.transpose = static_cast<int8_t>(transpose);
    route.notesOnly = !expression;
    if (!read)
      f.j_["cc"] = route.cc;
    else if (f.j_.contains("cc")) {
      const auto& list = f.j_["cc"];
      if (!list.is_array() || list.size() > kMidiOutSlots) f.fail("cc needs an array of up to eight numbers");
      route.cc.fill(0);
      for (std::size_t k = 0; k < list.size(); ++k) {
        const auto& n = list[k];
        if (!n.is_number_integer() || n.get<double>() < 0 || n.get<double>() >= 120 || !validOutgoingCC(n.get<int>()))
          f.fail("cc values must be 0, 2..63 or 65..119");
        route.cc[k] = n.get<uint8_t>();
      }
      f.j_.erase("cc");
    }
    f.finish();
    if (read) j.erase(key);
  }
  out.finish();
}

void songFields(json& j, bool read, Song& s) {
  Fields f(j, read, "song");
  f.field("bpm", s.bpm);
  f.field("rows_per_beat", s.rowsPerBeat);
  f.field("beats_per_bar", s.beatsPerBar);
  f.field("swing", s.swing);
  f.field("seed", s.seed);
  std::string chase = chaseName(s.chase);
  f.field("note_chase", chase);
  if (chase == "pitched")
    s.chase = ChaseMode::Pitched;
  else if (chase == "off")
    s.chase = ChaseMode::Off;
  else if (chase == "all")
    s.chase = ChaseMode::All;
  else
    f.fail("note_chase must be pitched, all or off");
  if (read && j.contains("track_names") && (!j["track_names"].is_array() || j["track_names"].empty() || j["track_names"].size() > kMaxTracks))
    f.fail("track_names needs one name per track, 1..256");
  f.field("track_names", s.names);
  if (read && j.contains("group_names") && (!j["group_names"].is_array() || j["group_names"].size() != kGroupCount))
    f.fail("group_names needs exactly four strings");
  f.field("group_names", s.groupNames);
  if (!read || j.contains("midi_out")) {
    midiFields(j["midi_out"], read, s.midiOut, s.trackCount());
    if (read) j.erase("midi_out");
  }
  f.list("patterns", s.patterns, patternFields, true);
  f.list(
      "order", s.order,
      [](Fields& a, Order& o) {
        a.field("pattern", o.pattern, true);
        a.field("label", o.label);
        a.field("repeat", o.repeat);
        a.field("transpose", o.transpose);
        a.field("bpm", o.bpm);
      },
      true);
  f.list("automation", s.lanes, laneFields);
  if (read && j.contains("clips") && j["clips"].size() > kMaxSongClips) f.fail("up to 1024 song clips");
  f.list("clips", s.clips, clipFields);
  if (read && j.contains("cues") && j["cues"].size() > kMaxCues) f.fail("up to 512 cues");
  f.list("cues", s.cues, [](Fields& cf, Cue& cue) {
    cf.field("id", cue.id, true);
    cf.field("title", cue.title, true);
    cf.field("status", cue.status);
    cf.field("row", cue.row);
    cf.field("end", cue.end);
    int track = cue.track + 1;
    cf.field("track", track);
    if (track < 0 || track > kMaxTracks) cf.fail("track must be 0..256, 0 for none");
    cue.track = track - 1;
    cf.field("owner", cue.owner);
    cf.field("detail", cue.detail);
    if (cf.read_ && cf.j_.contains("replies") && cf.j_["replies"].size() > kCueReplies) cf.fail("up to 16 replies");
    cf.list("replies", cue.replies, [](Fields& reply, CueReply& msg) {
      reply.field("by", msg.by, true);
      reply.field("text", msg.text, true);
    });
  });
  if (!read || j.contains("harmony")) {
    auto& h = s.harmony;
    Fields hf(j["harmony"], read, "song.harmony");
    hf.field("key", h.key);
    hf.field("octave", h.octave);
    hf.field("scale", h.scale);
    hf.field("smooth", h.smooth);
    auto readChord = [](Fields& a, Chord& c, const Harmony& context) {
      const bool byName = a.read_ && a.j_.contains("symbol");
      if (byName) {
        for (auto key : {"degree", "quality", "accidental", "bass", "custom"})
          if (a.j_.contains(key)) a.fail(std::string("symbol already supplies ") + key);
        std::string text;
        a.field("symbol", text, true);
        try {
          c = chordFromSymbol(context, text);
        } catch (const std::exception& ex) {
          a.fail(ex.what());
        }
      }
      a.field("degree", c.degree, !byName);
      a.field("accidental", c.accidental);
      a.field("quality", c.quality);
      a.field("inversion", c.inversion);
      a.field("octave", c.octave);
      a.field("voicing", c.voicing);
      a.field("bass", c.bass);
      if (a.read_ && a.j_.contains("custom")) {
        if (!a.j_["custom"].is_array()) a.fail("custom must be an array");
        for (const auto& i : a.j_["custom"])
          if (!i.is_number_integer() || i.get<double>() < 0 || i.get<double>() > 36) a.fail("invalid custom interval");
      }
      a.field("custom", c.custom);
      if (a.read_ ? a.j_.contains("octaves") : !c.octaves.empty()) {
        if (a.read_) {
          const auto& values = a.j_["octaves"];
          if (!values.is_array() || values.size() > kMaxPlayVoices) a.fail("invalid voice octave list");
          for (const auto& v : values)
            if (!v.is_number_integer() || v.get<double>() < -10 || v.get<double>() > 10)
              a.fail("each voice octave must be an integer in -10..10");
        }
        a.field("octaves", c.octaves);
      }
      a.field("rows", c.rows);
      a.field("velocity", c.velocity);
      a.field("gate", c.gate);
      a.field("strum", c.strum);
      if (a.read_ ? a.j_.contains("play") : c.play != ChordPlay{}) {
        Fields play(a.j_["play"], a.read_, a.path_ + ".play");
        play.field("mode", c.play.mode, true);
        play.field("step_rows", c.play.stepRows);
        if (a.read_ && play.j_.contains("steps") &&
            (c.play.mode != "custom" || !play.j_.at("steps").is_array() || play.j_.at("steps").size() > kMaxPlaySteps))
          play.fail("Supply 1..32 steps in custom mode only");
        if (a.read_ || !c.play.steps.empty())
          play.list("steps", c.play.steps, [](Fields& stepFields, PlayStep& step) {
            stepFields.field("pick", step.pick, true);
            if (stepFields.read_ && stepFields.j_.contains("voices")) {
              const auto& voices = stepFields.j_.at("voices");
              if (!voices.is_array() || voices.empty() || voices.size() > kMaxPlayVoices)
                stepFields.fail("voices needs 1..13 positions");
              for (const auto& i : voices)
                if (!i.is_number_integer() || i.get<double>() < 1 || i.get<double>() > kMaxPlayVoices)
                  stepFields.fail("voice positions must be integers in 1..13");
            }
            if (stepFields.read_ || !step.voices.empty()) stepFields.field("voices", step.voices);
            if (stepFields.read_ || step.accent != 0) stepFields.field("accent", step.accent);
            if (stepFields.read_ || step.gate != 0) stepFields.field("gate", step.gate);
          });
        play.finish();
        if (a.read_) a.j_.erase("play");
      }
    };
    auto chord = [&](Fields& a, Chord& c) { readChord(a, c, h); };
    hf.list("draft", h.draft, chord);
    hf.list("favorites", h.favorites, chord);
    if (read || h.padThru) hf.field("pad_thru", h.padThru);
    if (read && hf.j_.contains("pads") && hf.j_["pads"].size() > kChordPadCount) hf.fail("up to 16 chord pads");
    hf.list("pads", h.pads, [&](Fields& a, ChordPad& pad) {
      a.field("pad", pad.pad, true);
      if (pad.pad < 1 || pad.pad > kChordPadCount) a.fail("pad must be 1..16");
      if (a.read_) pad.trigger = kChordPadBase + pad.pad - 1;
      a.field("trigger", pad.trigger);
      if (a.read_ || !pad.label.empty()) a.field("label", pad.label);
      if (a.read_ ? a.j_.contains("chord") : bool(pad.chord)) {
        if (a.read_) pad.chord.emplace();
        Fields fch(a.j_["chord"], a.read_, a.path_ + ".chord");
        chord(fch, *pad.chord);
        fch.finish();
        if (a.read_) a.j_.erase("chord");
      }
    });
    hf.list("ideas", h.ideas, [&](Fields& idea, ChordIdea& i) {
      idea.field("name", i.name, true);
      idea.field("key", i.key);
      idea.field("octave", i.octave);
      idea.field("scale", i.scale);
      idea.field("smooth", i.smooth);
      Harmony context;
      context.key = i.key;
      context.scale = i.scale;
      idea.list("draft", i.draft, [&](Fields& a, Chord& c) { readChord(a, c, context); }, true);
    });
    hf.finish();
    if (read) j.erase("harmony");
  }
  f.finish();
}
}  // namespace
Song readSong(const nlohmann::json& j) {
  auto copy = j;
  Song s;
  songFields(copy, true, s);
  normalizeSong(s);
  return s;
}
nlohmann::json writeMidiRouting(MidiRouting routing, int tracks) {
  json j;
  midiFields(j, false, routing, tracks);
  return j;
}
nlohmann::json writeSong(const Song& song) {
  Song copy = song;
  json j;
  songFields(j, false, copy);
  return j;
}
}  // namespace ion
