#include <doctest.h>

#include <algorithm>
#include <filesystem>
#include <ftxui/screen/string.hpp>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>

#include "audio/wav.h"
#include "engine/sampler/sampler_engine.h"
#include "project/session.h"
#include "studio/check.h"
#include "studio/polyphony.h"
#include "ui/app.h"
#include "ui/theme.h"

using namespace ion;
namespace {
struct ScanRig {
  Config config;
  std::filesystem::path home =
      std::filesystem::temp_directory_path() / ("ion-check-" + std::to_string(std::random_device{}()));
  std::unique_ptr<Module> module = std::make_unique<Module>();
  Session s{*module, Paths::under(home), config};
  Song song;
  std::string error;
  ScanRig() { s.newProject("Diagnostics"); }
  ~ScanRig() { std::filesystem::remove_all(home); }
  void publish() {
    REQUIRE(s.setSong(song, "Test", error));
    REQUIRE(s.waitForSamples(3000));
    s.commitEdit();
  }
  auto keys(const std::vector<std::string>& input, int width = 90, int height = 24) {
    return ui::snapshot(s, *module, ui::ScreenId::Tracker, width, height, false, false, 0, input);
  }
};
Finding get(const ProjectCheck& result, const std::string& code) {
  auto it = std::find_if(result.findings.begin(), result.findings.end(), [&](const auto& f) { return f.code == code; });
  INFO(code);
  REQUIRE(it != result.findings.end());
  return *it;
}
}  // namespace

TEST_CASE("studio doctor: no events, drafts, unresolved automation, inactive and unlinked content") {
  ScanRig r;
  const auto before = r.s.revision();
  CHECK(checkReport(r.s)["findings"][0]["code"] == "no_events");
  CHECK(r.s.revision() == before);
  r.song.harmony.draft.push_back(chordFromSymbol(r.song.harmony, "Cmaj9#11"));
  Pattern unlinked;
  unlinked.id = "other";
  unlinked.lanes = {{"track1.pan", {{0, 0}}, false}, {"track1.fader", {}}};
  r.song.patterns.push_back(unlinked);
  r.song.lanes = {{"track3.no.engine", {{1.5, 0}}}, {"track2.fader", {{2, 120}, {3, 100}}}, {"master.trim", {{64, 0}}}};
  r.publish();
  auto report = checkProject(r.s);
  CHECK(report.counts == std::array<int, 3>{2, 1, 4});
  CHECK(get(report, "unlinked_pattern").at.pattern == "other");
  CHECK(get(report, "disabled_lane").at.absolute == -1);
  CHECK(get(report, "empty_lane").at.row == 0);
  CHECK(get(report, "missing_control").at.track == 2);
  CHECK(get(report, "missing_control").at.globalLane);
  CHECK(get(report, "value_clipped").count == 2);
  CHECK(get(report, "value_clipped").at.absolute == 2);
  CHECK(get(report, "lane_after_end").at.absolute == 64);
  CHECK(get(report, "draft_only").page == CheckPage::Chords);
  CheckFilter filter;
  filter.through = Severity::Warning;
  filter.limit = 2;
  auto results = checkReport(r.s, filter);
  CHECK(results["total"] == 3);
  CHECK(results["next"] == 2);
  CHECK(results["findings"][0]["location"]["row"] == 1.5);
  CHECK(results["findings"][0]["location"]["track"] == 3);
  filter.offset = 2;
  CHECK(checkReport(r.s, filter)["next"].is_null());
  filter.offset = 2147483647;
  CHECK(checkReport(r.s, filter)["next"].is_null());
  filter.pattern = "absent";
  CHECK_THROWS(checkReport(r.s, filter));
}

TEST_CASE("studio doctor: transposition, deterministic chance, mute automation and group paths") {
  ScanRig r;
  auto& p = r.song.patterns[0];
  p.rows = 4;
  r.song.order[0].repeat = 3;
  r.song.order[0].transpose = 3;
  p.notes = {{1, 0, 127}, {2, 1, 60}, {0, 2, 60}, {0, 3, 60}, {0, 4, 60}};
  p.notes[1].chance = 0;
  p.notes[2].ratchet = 4;
  p.lanes = {{"track3.output", {{0, 1}}}};
  r.song.lanes = {{"group1.mute", {{0, 1}, {4, 0}}}, {"track4.mute", {{4, 1}}}, {"track3.solo", {{8, 1}}}};
  r.publish();
  auto report = checkProject(r.s);
  CHECK(report.attacks == std::array<int, kTrackCount>{0, 0, 12, 3, 3});
  CHECK(get(report, "transpose_range").count == 3);
  CHECK(get(report, "chance_silent").count == 3);
  CHECK(get(report, "no_instrument").count == 12);
  CHECK(get(report, "track_muted").at.repeat == 1);
  CHECK(get(report, "track_muted").count == 2);
  CHECK(get(report, "group_muted").at.scope == kFirstGroup);
  CHECK(get(report, "group_muted").count == 4);
  CHECK(get(report, "solo_excluded").at.track == 4);
  CHECK(get(report, "solo_excluded").at.absolute == 8);
}

TEST_CASE("studio doctor: held keys on a complex chord and automated limits") {
  ScanRig r;
  auto& p = r.song.patterns.front();
  auto chord = chordFromSymbol(r.song.harmony, "Dbmaj9(#11,13)/Ab");
  auto voicing = voiceChord(r.song.harmony, chord).pitches;
  REQUIRE(voicing.size() >= 6);
  REQUIRE(voicing.size() <= 8);
  for (int pitch : voicing) p.notes.push_back({9, 0, pitch});
  r.s.setEngine(0, EngineType::Plaits);
  auto limit = polyphony(r.s, 0);
  REQUIRE(limit.voices);
  r.s.setParam(*limit.voices, 2);
  r.publish();
  auto item = get(checkProject(r.s), "voice_limit");
  CHECK(item.canFit);
  CHECK(item.need == static_cast<int>(voicing.size()));
  CHECK(item.capacity == 2);
  CHECK(item.at.row == 9);
  CHECK(item.at.source == static_cast<int>(voicing.size() - 1));
  REQUIRE(fitVoices(r.s, 0, item.need));
  CHECK(checkProject(r.s).findings.empty());
  r.song.lanes = {{"track1.plaits.poly", {{0, 2}}}};
  r.publish();
  auto limited = get(checkProject(r.s), "voice_limit");
  CHECK_FALSE(limited.canFit);
  CHECK(limited.capacity == 2);
  p.lanes = {{"track1.plaits.poly", {{9, 8}}}};
  r.publish();
  CHECK(checkProject(r.s).findings.empty());
}

TEST_CASE("studio doctor: silence from sample zones, unmapped triggers, missing media and FM patches") {
  ScanRig r;
  r.s.setEngine(0, EngineType::Sampler);
  r.s.setParam(engineParamRef(0, SamplerEngine::kLowKey), 61);
  r.s.setEngine(1, EngineType::Drum);
  r.s.setEngine(2, EngineType::Fm);
  r.s.setPadSample(1, 3, "missing-sample.wav");
  auto& p = r.song.patterns[0];
  p.notes = {{0, 0, 60}, {0, 1, DrumEngine::kFirstNote}, {0, 1, 0}, {0, 2, 60}};
  p.clips = {{"missing-clip.wav", 2, 12, 2}};
  r.publish();
  auto report = checkProject(r.s);
  CHECK(get(report, "drum_empty").at.pad == 0);
  CHECK(get(report, "drum_unmapped").at.pitch == 0);
  CHECK(get(report, "sampler_empty").at.track == 0);
  CHECK(get(report, "key_range").at.pitch == 60);
  CHECK(get(report, "no_fm_patch").at.track == 2);
  CHECK(get(report, "clip_unavailable").at.clip == 0);
  CHECK(get(report, "pad_unavailable").at.pad == 3);
  CHECK(report.counts[0] == 2);
}

TEST_CASE("studio doctor: differing tempos can silence a linked trimmed clip") {
  ScanRig r;
  std::filesystem::create_directories(r.home);
  auto file = r.home / "window.wav";
  REQUIRE(wav::write(file, {48000, 1, std::vector<float>(7000, .001f)}, r.error));
  Clip clip{file.string(), 2, 1, 1};
  clip.trimIn = 1;
  r.song.patterns[0].clips = {clip};
  r.song.order = {{"01", "", 1, 0, 240}, {"01", "", 2, 0, 60}};
  r.publish();
  auto report = checkProject(r.s);
  auto window = get(report, "empty_window");
  CHECK(window.count == 2);
  CHECK(window.at.order == 1);
  CHECK(window.at.absolute == 65);
  CHECK(report.clips[2] == 1);
  CHECK(get(report, "external_clip").at.clip == 0);
}

TEST_CASE("studio doctor: navigate to a fractional song point and the correct clip and mute strip") {
  ScanRig r;
  auto& p = r.song.patterns[0];
  p.rows = 4;
  r.song.order[0].repeat = 3;
  r.song.lanes = {{"track4.fader", {{9.25, 200}}}};
  p.clips = {{"absent-first.wav", 1, 0, 1}, {"absent-other.wav", 3, 0, 1}};
  r.publish();
  auto frame = r.keys({"^D", "/", "f", "a", "d", "e", "r", "Return", "Return"});
  INFO(frame);
  CHECK(frame.find("track4.fader") != std::string::npos);
  CHECK(frame.find("9.25") != std::string::npos);
  frame = r.keys({"^D", "4", "/", "o", "t", "h", "e", "r", "Return", "Return"});
  CHECK(frame.find("absent-other.wav") != std::string::npos);
  p.clips.clear();
  p.notes = {{1, 3, 60}};
  r.song.lanes = {{"track4.output", {{0, 3}}}, {"group3.mute", {{0, 1}}}};
  r.song.groupNames[2] = "Muted test";
  r.publish();
  frame = r.keys({"^D", "End", "Return"});
  CHECK(frame.find("Muted test") != std::string::npos);
}

TEST_CASE("studio doctor: voice repair preserves the chord and can be undone") {
  ScanRig r;
  auto chord = chordFromSymbol(r.song.harmony, "Dbmaj9(#11,13)/Ab");
  auto pitch = voiceChord(r.song.harmony, chord).pitches;
  for (int n : pitch) r.song.patterns[0].notes.push_back({9, 0, n});
  r.s.setEngine(0, EngineType::Plaits);
  r.s.setParam(*polyphony(r.s, 0).voices, 2);
  r.publish();
  const auto before = r.s.song();
  auto frame = r.keys({"^K", "d", "o", "c", "t", "o", "r", "Return", "F4"});
  INFO(frame);
  CHECK(frame.find("No issues found") != std::string::npos);
  CHECK(polyphony(r.s, 0).current == static_cast<int>(pitch.size()));
  CHECK(r.s.song() == before);
  frame = r.keys({"^D", "^Z"});
  CHECK(frame.find("F4  Fit") != std::string::npos);
  CHECK(polyphony(r.s, 0).current == 2);
  CHECK(r.s.song() == before);
}

TEST_CASE("studio text: display cells, long paths and backspace across prompts") {
  using namespace ion::ui;
  const std::string accent = "e\u0301";
  CHECK(fit("音階", 2) == "…");
  CHECK(fit("音階", 3) == "音…");
  CHECK(fitTail("音階", 3) == "…階");
  CHECK(fitTail("音階", 2) == "…");
  CHECK(fit(accent + "AB", 2) == accent + "…");
  CHECK(fit("Test", 0).empty());
  CHECK(fit("音階", 4) == "音階");
  CHECK(fitTail("/tmp/音階/recordings/take.wav", 10) == "…/take.wav");
  std::string value = "a音" + accent;
  eraseGlyph(value);
  CHECK(value == "a音");
  eraseGlyph(value);
  CHECK(value == "a");
  eraseGlyph(value);
  eraseGlyph(value);
  CHECK(value.empty());
  for (int width = 0; width < 12; ++width) {
    auto source = "ド/音/abc" + accent + "♯/鼓音.wav";
    for (auto cropped : {fit(source, width), fitTail(source, width)}) {
      CHECK(ftxui::string_width(cropped) <= width);
      CHECK_NOTHROW((void)nlohmann::json(cropped).dump());
    }
  }
  ScanRig r;
  auto frame = r.keys({"^D", "/", "音", "Backspace"});
  CHECK(frame.find("No arranged note") != std::string::npos);
  frame = r.keys({"A", "h", "^U", std::string(60, 'a'), "階", accent, "Backspace"}, 60, 24);
  CHECK(frame.find("…aaaa") != std::string::npos);
  CHECK(frame.find("階") != std::string::npos);
  CHECK(frame.find(accent) == std::string::npos);
}

TEST_CASE("studio text: header preserves transport status and separates the project name from actions") {
  ScanRig r;
  r.s.newProject("Project check and a longer suffix");
  for (int width : {60, 72, 76, 80, 95, 105, 109, 110, 112, 118, 124, 126, 128, 132, 140, 153, 155, 160, 180, 192}) {
    CAPTURE(width);
    auto view = r.keys({}, width, 24);
    auto header = view.substr(0, view.find('\n'));
    INFO(header);
    CHECK(header.find("no audio") != std::string::npos);
    CHECK(header.find("redoP") == std::string::npos);
    CHECK(ftxui::string_width(header) <= width);
  }
}
