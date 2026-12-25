#include <sstream>
#include <iterator>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <thread>

#include "app/brief.h"
#include "app/find_chords.h"
#include "app/print_command.h"
#include "app/read_project.h"
#include "app/listen_command.h"
#include "app/sample_commands.h"
#include "app/sound_commands.h"
#include "app/version_commands.h"
#include "library/drum_sounds.h"
#include "project/changes.h"
#include "project/document.h"
#include "project/media.h"
#include "project/proposal.h"
#include "project/session.h"
#include "studio/agent.h"
#include "studio/bounce.h"
#include "studio/check.h"
#include "studio/chord_read_json.h"
#include "studio/freeze.h"
#include "studio/groove_json.h"
#include "studio/steps_json.h"
#include "studio/chord_parts.h"
#include "studio/chart.h"
#include "studio/kits.h"
#include "studio/setup.h"
#include "studio/comp_edit.h"
#include "studio/effect_preset.h"
#include "studio/midi_file.h"
#include "studio/mix_reference.h"
#include "studio/pattern_pool.h"
#include "studio/query.h"
#include "studio/reference.h"
#include "studio/stretch.h"
#include "studio/tones.h"
#include "project/live.h"
#include "app/open_project.h"

namespace {
using json = nlohmann::json;
json liveState;            // the program's last answer, when the project is open in it
bool recovered = false;    // the project included work from an autosave
std::string editName = "agent edit";
}  // namespace

namespace ion {
// The project as it is now: what's on screen if it's open in the program, else
// work left in an autosave, else the saved file. Saving goes back the same way.
void openProject(Session& s, const std::string& name, bool recover) {
  std::string error;
  if (auto reply = live::ask(s.paths(), name, {{"cmd", "state"}})) {
    auto save = [paths = s.paths(), name, basis = reply->at("document").get<std::string>()](std::string& document,
                                                                                             std::string& why) mutable {
      try {
        auto done = live::ask(paths, name,
                              {{"cmd", "apply"}, {"revision", revisionOf(basis)}, {"document", document}, {"label", editName}});
        if (!done) throw std::runtime_error("The program closed before the edit arrived. Run the command again");
        document = done->at("document").get<std::string>();
        basis = document;
        liveState = *done;
        return true;
      } catch (const std::exception& e) {
        why = e.what();
        return false;
      }
    };
    if (!s.attach(name, reply->at("document").get<std::string>(), save, error)) throw std::runtime_error(error);
    liveState = std::move(*reply);
    return;
  }
  const bool saved = s.load(name, error);
  if (recover && s.hasRecovery(name)) {
    if (!s.recover(name, error)) throw std::runtime_error(error);
    recovered = true;
  } else if (!saved)
    throw std::runtime_error(error);
}
}  // namespace ion

namespace {
using namespace ion;
constexpr auto usage = R"(ion · agent interface
ion-song list | harmony | capabilities
ion-song schema [edit|song|project] [--short]
ion-song catalog mixer|mod|ENGINE|EFFECT [--short]
ion-song sounds [--short] [--query WORDS] [--engine ENGINE] [--family NAME] [--min-voices N] [--factory] [--limit N] [--offset N]
ion-song sounds --id SOUND_ID
ion-song multisamples [--query WORDS]   (folders with a file per note)
ion-song phrases FILE [--longest SECONDS]   (where the phrases of a recording are, and their notes)
ion-song samples --roots   (the folders set up in ion)
ion-song patches [--query "WORDS is:dark -is:short"] [--category NAME] [--like dx7:ID] [--starred] [--limit N] [--offset N]
ion-song save-sound NAME LABEL --track N [--revision TOKEN]
ion-song setups [--id ID]
ion-song kits [--id ID]
ion-song effect-presets [EFFECT]   (every effect and its presets, or one with all its values)
ion-song scan-samples DIR|FILE... [--refresh]
ion-song samples [--query TEXT] [--category TYPE] [--sort name|shortest|longest|recent|tempo|folder]
                 [--starred] [--status ready|missing|invalid|long|any] [--current]
                 [--root DIR]... [--project NAME] [--offset N] [--limit N]
ion-song tag-sample FILE [--tags TEXT] [--star yes|no]
ion-song chord SYMBOL [--key NOTE] [--scale ID] [--voicing ID] [--octave N] [--inversion N]
ion-song identify NOTE...     (one held chord, MIDI numbers 0..127)
ion-song cues NAME [--status marker|open|done] [--inbox|--at ROW|--from ROW --end ROW]
                   [--id ID] [--track N] [--query TEXT] [--owner NAME] [--offset N --limit N]
                   [--revision TOKEN] [--edit FILE|- | --proposal ID | --version ID]
ion-song next-chords NAME [--slot N | --insert N] [--direction mix|settle|bright|dark|float|tension|surprise]
                     [--color any|simple|color|rich|airy|tense] [--chromatic] [--loop] [--keep-top] [--keep-bass]
                     [--max-voices N] [--offset N] [--limit N] [--revision TOKEN] [--edit FILE|- | --proposal ID | --version ID]
ion-song chart NAME [--line TEXT [--mode append|insert|slot|replace] [--at SLOT] [--rows N] [--color 3|7|9|11|13]]
               [--revision TOKEN] [--edit FILE|- | --proposal ID | --version ID]
ion-song parts NAME [--layout single|split|trio|layers|roll|weave|divide] [--track N] [--first SLOT --end SLOT]
               [--start | [--order N] [--row N [--replace]]] [--ripple] [--revision TOKEN] [--edit FILE|- | --proposal ID | --version ID]
ion-song steps NAME (--pattern ID | --order N) [--track N [--pitch MIDI]] [--from ROW --end ROW] [--midi]
               [--revision TOKEN] [--edit FILE|- | --proposal ID | --version ID]
ion-song groove NAME --pattern ID --track N [--from ROW --end ROW] [--divisions N] [--cycle N] [--group PERCENT]
                [--revision TOKEN] [--edit FILE|- | --proposal ID | --version ID]
ion-song read-chords NAME (--pattern ID | --order N) --track N [--from ROW --end ROW]
                     [--minimum N --window N --full --fold] [--revision TOKEN]
                     [--edit FILE|- | --proposal ID | --version ID]
ion-song find-chords [NAME [--slot N] [--at ROW [--track N]] [--revision TOKEN]]
                     [--key NOTE] [--scale ID] [--octave N]   (without NAME)
                     [--keep NOTES] [--avoid NOTES] [--root NOTE] [--top NOTE|MIDI] [--bass NOTE]
                     [--chromatic] [--color any|simple|color|rich|airy|tense] [--voicing ID]
                     [--max-voices N] [--text WORDS] [--offset N] [--limit N]
ion-song new NAME [EDIT.json|-] [--dry-run]
ion-song apply NAME EDIT.json|- [--dry-run] [--full]
ion-song live NAME [play|stop|show] [--row N] [--end N] [--loop] [--track N]   (when it's open in ion)
ion-song propose NAME TITLE EDIT.json|- [--message TEXT] [--dry-run]
ion-song proposals NAME [--archived]
ion-song proposal NAME ID [--edit] [--details]
ion-song history NAME [--kind all|named|automatic] [--revision TOKEN] [--offset N] [--limit N]
ion-song checkpoint NAME TITLE --revision TOKEN [--version ID]
ion-song version NAME ID [--revision TOKEN] [--part project|song|harmony|pattern] [--pattern ID] [--details]
ion-song restore NAME ID --revision TOKEN [--part project|song|harmony|pattern] [--pattern ID] [--details] [--dry-run]
ion-song fork-version NAME ID NEW_NAME
ion-song import NAME PROJECT.json|- [--collect] [--dry-run]
ion-song midi-import NAME IN.mid [--append] [--revision TOKEN] [--cc] [--empty] [--no-expression]
                     [--channel 1..16] [--track N] [--grid N] [--rows N] [--dry-run]
ion-song midi-export NAME OUT.mid [--track N] [--from ROW] [--end ROW] [--cc] [--no-expression] [--revision TOKEN]
ion-song stretch NAME (--order N | --song) --clip N [--rows COUNT] [--pitch SEMITONES] [--source window|visible]
                 [--quality fast|fine] [--formants] [--revision TOKEN] [--dry-run]
ion-song fork NAME NEW_NAME
ion-song collect NAME [--revision TOKEN]
ion-song brief NAME [--cue ID] [--at SONG_ROW] [--rows 1..64] [--track N] [--linked] [--midi]
ion-song inspect|show|song|validate NAME
ion-song inspect NAME [--proposal ID | --version ID]
ion-song read NAME [--pattern ID | --track N] [--path /song/order] [--keys] [--offset N] [--limit N]
              [--revision TOKEN] [--proposal ID | --version ID]
ion-song mixes NAME [MIX]
ion-song media NAME [--missing | --file STORED_PATH] [--candidates [--root DIR ...]]
               [--offset N] [--limit N] [--revision TOKEN] [--edit EDIT.json|- | --proposal ID | --version ID]
ion-song doctor NAME [--level error|warning|info] [--code CODE] [--pattern ID] [--track N]
                [--offset N] [--limit N] [--revision TOKEN] [--edit EDIT.json|- | --proposal ID | --version ID]
ion-song takes NAME [--file recordings/TAKE.wav [--pattern ID] [--row N] [--track N]
                    [--order N] [--repeat N]] [--revision TOKEN]
ion-song timeline NAME [--track N] [--revision TOKEN] [--edit EDIT.json|- | --proposal ID]
                  [--from ROW] [--end ROW] [--kind all|section|note|cut|clip] [--limit N] [--offset N]
ion-song timeline NAME --overview COLUMNS [--track N] [--from ROW --end ROW] [--revision TOKEN]
ion-song timeline NAME --at ROW [--track N] [--param KEY ...] [--revision TOKEN] [--edit EDIT.json|- | --proposal ID]
ion-song params NAME [KEY_PREFIX] [--short]   (one line each: value, then range or choices)
ion-song compare NAME REFERENCE [--from ROW] [--bars 1..16] [--offset SECONDS] [--revision TOKEN]
                 [--mix NAME] [--pattern ID] [--edit EDIT.json|- | --proposal ID | --version ID]
ion-song listen NAME [--picture FILE.png] [--from ROW --end ROW] [--role TRACK=ROLE ...] [--edit EDIT.json|-]
ion-song balance NAME [--role TRACK=ROLE ...] [--loud LUFS] [--from ROW --end ROW] [--dry-run]
                 (faders, and the pads of your own kits; --loud -14 also brings the whole mix up)
ion-song freeze NAME TRACK...|--all    play recordings of heavy tracks until they change; unfreeze NAME TRACK...|--all
ion-song analyze NAME [--revision TOKEN] [--from ROW] [--end ROW] [--tail SECONDS] [--target LUFS] [--peak DBTP]
                 [--mix MIX] [--edit EDIT.json|-] [--spectrum SCOPE] [--profile 1..256]
ion-song print NAME --source trackN|group1..group4|delay|reverb|master [--tap post|dry|instrument]
               [--from ROW --end ROW] [--tail SECONDS] [--preroll] [--target clip|sampler|drum|file]
               [--to-track N] [--pad N] [--layer] [--mute-source] [--revision TOKEN]
               [--edit EDIT.json|- | --proposal ID | --version ID] [--dry-run]
ion-song render NAME OUT.wav [--bits 16|24|32] [--tail SECONDS] [--stems DIR] [--sources DIR]
                [--from ROW] [--end ROW] [--target LUFS] [--peak DBTP] [--revision TOKEN]
                [--mix MIX] [--edit EDIT.json|-] [--spectrum SCOPE] [--profile 1..256]

All results are JSON. Put --compact before the command for single-line output. Use ION_HOME for an isolated workspace.
Timeline, analyze and render also take --proposal ID or --version ID in place of --edit.
Use --pattern ID with timeline, analyze or render to hear one isolated pattern at song tempo.
Use - to read an edit object from stdin. See docs/AGENTS.md.
)";

void require(bool ok, const std::string& message) {
  if (!ok) throw std::runtime_error(message);
}
json spectralLevels(int scope, const SpectrumReport& report) {
  const double total = report.total.power(SpectrumChannel::Stereo);
  auto db = [](double p) { return p > 0 ? json(10 * std::log10(p)) : json(nullptr); };
  auto levels = [&](const SpectrumBin& b) {
    const double power = b.power(SpectrumChannel::Stereo);
    const double lr = std::sqrt(b.left * b.right);
    return json{{"rms_dbfs", db(power)},
                {"left_dbfs", db(b.left)},
                {"right_dbfs", db(b.right)},
                {"mid_dbfs", db(b.mid)},
                {"side_dbfs", db(b.side)},
                {"fraction", total > 0 ? json(power / total) : json(nullptr)},
                {"side_fraction", power > 0 ? json(std::clamp(b.side / power, 0., 1.)) : json(nullptr)},
                {"correlation", lr > 0 ? json(std::clamp((b.mid - b.side) / lr, -1., 1.)) : json(nullptr)}};
  };
  auto bands = json::array();
  for (const auto& band : report.bands) {
    auto item = levels(band.energy);
    item["low_hz"] = band.lowHz;
    item["high_hz"] = band.highHz;
    bands.push_back(std::move(item));
  }
  return {{"scope", scopeKey(scope)},       {"frames", report.frames},    {"window", "hann"},
          {"window_frames", kSpectrumSize}, {"hop_frames", kSpectrumHop}, {"bin_hz", kBinHz},
          {"total", levels(report.total)},  {"bands", std::move(bands)}};
}
json readEdit(const std::string& path) {
  std::ifstream file;
  if (path != "-") {
    file.open(path);
    require(file.good(), "cannot read " + path);
  }
  std::istream& in = path == "-" ? std::cin : file;
  std::string document;
  char block[16384];
  while (in) {
    in.read(block, sizeof block);
    document.append(block, static_cast<std::size_t>(in.gcount()));
    require(document.size() <= 256 * 1024 * 1024, "edit exceeds 256 MiB");
  }
  require(in.eof(), "cannot read edit");
  return parseDocument(document);
}
void previewChanges(Session& session, const std::optional<std::string>& edit,
                    const std::optional<std::string>& proposal, const std::optional<std::string>& version = {}) {
  require(edit.has_value() + proposal.has_value() + version.has_value() <= 1,
          "Choose just one of --edit, --proposal and --version");
  std::string error;
  if (version) {
    if (!session.fromJson(readVersion(session, *version).document, error)) throw std::runtime_error(error);
    return;
  }
  if (edit) applyEdit(session, readEdit(*edit));
  if (!proposal) return;
  const auto review = session.reviewProposal(*proposal);
  require(review.ready(),
          review.error.empty() ? "Proposal overlaps saved edits · inspect it with ion-song proposal" : review.error);
  if (!session.fromJson(review.previewDocument(true), error)) throw std::runtime_error(error);
}
json cueCommand(Session& s, const std::vector<std::string>& args) {
  CueFilter filter;
  int at = -1, offset = 0, limit = 64;
  const auto revision = s.revision();
  std::optional<std::string> edit, proposal, version;
  std::set<std::string> used;
  for (std::size_t i = 2; i < args.size(); ++i) {
    const auto& key = args[i];
    require(used.insert(key).second, "Repeated option " + key);
    if (key == "--inbox") {
      filter.inbox = true;
      continue;
    }
    require(i + 1 < args.size() && !args[i + 1].empty(), "Missing value for " + key);
    const auto& value = args[++i];
    if (key == "--revision")
      require(revision == value, "Revision conflict · read the project again");
    else if (key == "--edit")
      edit = value;
    else if (key == "--version")
      version = value;
    else if (key == "--proposal")
      proposal = value;
    else if (key == "--id")
      filter.id = value;
    else if (key == "--query")
      filter.query = value;
    else if (key == "--owner")
      filter.owner = value;
    else if (key == "--status")
      filter.status = value;
    else {
      require(value.find_first_not_of("0123456789") == std::string::npos && value.size() <= 9,
              "Expected integer for " + key);
      const int n = std::stoi(value);
      if (key == "--at")
        at = n;
      else if (key == "--from")
        filter.from = n;
      else if (key == "--end")
        filter.end = n;
      else if (key == "--track") {
        require(n >= 1 && n <= kMaxTracks, "Use track 1..256");
        filter.track = n - 1;
      } else if (key == "--limit")
        limit = n;
      else if (key == "--offset")
        offset = n;
      else
        throw std::invalid_argument("Unknown cues option " + key);
    }
  }
  require(offset <= kMaxCues && limit > 0 && limit <= 256, "Use offset 0..512 and limit 1..256");
  require(filter.status.empty() || filter.status == "open" || filter.status == "marker" || filter.status == "done",
          "Status must be marker, open or done");
  require(filter.id.size() <= 48 && filter.owner.size() <= 48 && filter.query.size() <= 512, "Cue filter too long");
  require((at >= 0) + filter.inbox + (filter.from >= 0 || filter.end >= 0) <= 1,
          "Choose one of --at, --inbox or a row range");
  previewChanges(s, edit, proposal, version);
  const auto& song = s.song();
  const int rows = song.totalRows();
  if (at >= 0) {
    filter.from = at;
    filter.end = at + 1;
  }
  if (filter.from >= 0 || filter.end >= 0) {
    if (filter.from < 0) filter.from = 0;
    if (filter.end < 0) filter.end = rows;
    require(filter.from < filter.end && filter.end <= rows, "Cue range outside arrangement");
  }
  int total = 0;
  json items = json::array();
  for (const auto& cue : song.cues) {
    if (!matchesCue(cue, filter)) continue;
    const int index = total++;
    if (index < offset || index >= offset + limit) continue;
    json replies = json::array();
    for (const auto& r : cue.replies) replies.push_back({{"by", r.by}, {"text", r.text}});
    json location = nullptr;
    if (cue.row >= 0) {
      const auto loc = locateCue(song, cue.row);
      location = {{"order", loc.order},
                  {"repeat", loc.repeat},
                  {"pattern", song.order[loc.order].pattern},
                  {"local_row", loc.local},
                  {"bar", cue.row / (song.beatsPerBar * song.rowsPerBeat)},
                  {"beat", (cue.row / song.rowsPerBeat) % song.beatsPerBar},
                  {"step", cue.row % song.rowsPerBeat}};
    }
    items.push_back({{"id", cue.id},
                     {"title", cue.title},
                     {"owner", cue.owner},
                     {"detail", cue.detail},
                     {"status", cue.status},
                     {"row", cue.row},
                     {"end", cue.end},
                     {"track", cue.track + 1},
                     {"position", std::move(location)},
                     {"replies", std::move(replies)}});
  }
  json result = {{"project", s.name()},
                 {"revision", revision},
                 {"rows", rows},
                 {"total", total},
                 {"preview", edit || proposal || version},
                 {"written", false},
                 {"offset", offset},
                 {"next_offset", offset + limit < total ? json(offset + limit) : json(nullptr)},
                 {"cues", std::move(items)}};
  if (proposal) result["proposal_id"] = *proposal;
  if (version) result["version_id"] = *version;
  return result;
}
json musicReport(Session& s, const std::vector<std::string>& args) {
  const bool next = args.front() == "next-chords";
  const bool parts = args.front() == "parts";
  const bool brief = args.front() == "brief";
  const bool chart = args.front() == "chart";
  const bool groove = args.front() == "groove";
  const bool steps = args.front() == "steps";
  json fields = json::object();
  std::set<std::string> used;
  std::optional<std::string> edit, proposal, version;
  const auto revision = s.revision();
  for (std::size_t i = 2; i < args.size(); ++i) {
    const auto& option = args[i];
    require(used.insert(option).second, "Repeated option " + option);
    if ((parts && (option == "--replace" || option == "--ripple" || option == "--start")) ||
        (!next && !parts && !chart && !brief && !groove && !steps && (option == "--fold" || option == "--full")) ||
        ((steps || brief) && option == "--midi") || (brief && option == "--linked") ||
        (next && (option == "--loop" || option == "--chromatic" || option == "--keep-top" || option == "--keep-bass"))) {
      fields[option.substr(2)] = true;
      continue;
    }
    require(i + 1 < args.size() && !args[i + 1].empty(), "Missing value for " + option);
    const auto& v = args[++i];
    if (option == "--revision")
      require(v == revision, "Revision conflict · read the project again");
    else if (option == "--edit")
      edit = v;
    else if (option == "--version")
      version = v;
    else if (option == "--proposal")
      proposal = v;
    else if (brief) {
      if (option == "--cue")
        fields["cue"] = v;
      else if (option == "--at" || option == "--rows" || option == "--track") {
        require(v.find_first_not_of("0123456789") == std::string::npos && v.size() <= 9, "Expected integer for " + option);
        fields[option.substr(2)] = std::stoi(v);
      } else
        throw std::invalid_argument("Unknown brief option " + option);
    } else if (chart) {
      if (option == "--line" || option == "--mode")
        fields[option.substr(2)] = v;
      else if (option == "--rows" || option == "--color" || option == "--at") {
        require(v.find_first_not_of("0123456789") == std::string::npos, "Expected integer for " + option);
        fields[option.substr(2)] = std::stoi(v);
      } else
        throw std::invalid_argument("Unknown chart option " + option);
    } else if (parts) {
      if (option == "--layout")
        fields["layout"] = v;
      else if (option == "--order" || option == "--track" || option == "--first" || option == "--end" ||
               option == "--row") {
        require(v.find_first_not_of("0123456789") == std::string::npos, "Expected integer for " + option);
        fields[option.substr(2)] = std::stoi(v);
      } else
        throw std::invalid_argument("Unknown parts option " + option);
    } else if (next) {
      if (option == "--direction" || option == "--color")
        fields[option.substr(2)] = v;
      else if (option == "--slot" || option == "--insert" || option == "--max-voices" || option == "--offset" ||
               option == "--limit") {
        require(v.find_first_not_of("0123456789") == std::string::npos, "Expected integer for " + option);
        fields[option.substr(2)] = std::stoi(v);
      } else
        throw std::invalid_argument("Unknown next-chords option " + option);
    } else if (option == "--pattern")
      fields["pattern"] = v;
    else if (groove && option == "--group") {
      std::size_t pos = 0;
      const double group = std::stod(v, &pos);
      require(pos == v.size() && std::isfinite(group), "Expected a number for --group");
      fields["group"] = group;
    } else if (option == "--from" || option == "--end" || option == "--track" ||
               (steps ? (option == "--pitch" || option == "--order")
                : groove ? (option == "--divisions" || option == "--cycle")
                       : (option == "--order" || option == "--minimum" || option == "--window"))) {
      require(v.find_first_not_of("0123456789") == std::string::npos, "Expected integer for " + option);
      fields[option.substr(2)] = std::stoi(v);
    } else
      throw std::invalid_argument("Unknown " + args.front() + " option " + option);
  }
  previewChanges(s, edit, proposal, version);
  auto result = next ? nextChordReport(s.song(), fields)
                : brief ? briefReport(s, fields)
                : chart ? chartReport(s.song(), fields)
                : parts ? partReport(s, fields)
                : steps ? stepReport(s.song(), fields, [&](int track, int key) { return padKeyName(s, track, key); })
                : groove ? grooveReport(s.song(), fields) : chordReadReport(s.song(), fields);
  result["revision"] = revision;
  result["preview"] = edit || proposal || version;
  if (proposal) result["proposal_id"] = *proposal;
  if (version) result["version_id"] = *version;
  return result;
}
json mediaCommand(Session& session, const std::vector<std::string>& args) {
  MediaOptions options;
  std::optional<std::string> edit, proposal, version;
  std::set<std::string> used;
  for (std::size_t i = 2; i < args.size(); ++i) {
    const auto& option = args[i];
    require(option == "--root" || used.insert(option).second, "Duplicate option " + option);
    if (option == "--missing")
      options.missing = true;
    else if (option == "--candidates")
      options.candidates = true;
    else {
      require(i + 1 < args.size() && !args[i + 1].empty(), "Missing value for " + option);
      const auto& value = args[++i];
      if (option == "--revision")
        require(value == session.revision(), "Revision conflict · read the project again");
      else if (option == "--file")
        options.source = value;
      else if (option == "--edit")
        edit = value;
      else if (option == "--proposal")
        proposal = value;
      else if (option == "--version")
        version = value;
      else if (option == "--root")
        options.roots.push_back(std::filesystem::absolute(expandHome(value)).lexically_normal());
      else if (option == "--limit" || option == "--offset") {
        require(value.find_first_not_of("0123456789") == std::string::npos, "Expected integer for " + option);
        (option == "--limit" ? options.limit : options.offset) = std::stoi(value);
      } else
        throw std::invalid_argument("Unknown media option " + option);
    }
  }
  require(options.roots.empty() || options.candidates, "Use --root with --candidates");
  previewChanges(session, edit, proposal, version);
  require(session.waitForSamples(60000), "Timed out loading media");
  auto result = mediaReport(session, options);
  result["preview"] = edit || proposal || version;
  if (proposal) result["proposal_id"] = *proposal;
  if (version) result["version_id"] = *version;
  return result;
}
json doctorCommand(Session& session, const std::vector<std::string>& args) {
  CheckFilter filter;
  std::set<std::string> used;
  std::optional<std::string> edit, proposal, version;
  for (std::size_t i = 2; i < args.size(); i += 2) {
    const auto& option = args[i];
    require(i + 1 < args.size() && !args[i + 1].empty(), "Missing value for " + option);
    const auto& value = args[i + 1];
    require(used.insert(option).second, "Duplicate option " + option);
    if (option == "--revision")
      require(value == session.revision(), "Revision conflict · read the project again");
    else if (option == "--edit")
      edit = value;
    else if (option == "--proposal")
      proposal = value;
    else if (option == "--version")
      version = value;
    else if (option == "--code")
      filter.code = value;
    else if (option == "--pattern")
      filter.pattern = value;
    else if (option == "--level") {
      if (value == "error")
        filter.through = Severity::Error;
      else if (value == "warning")
        filter.through = Severity::Warning;
      else
        require(value == "info", "Choose error, warning or info");
    } else if (option == "--track" || option == "--limit" || option == "--offset") {
      require(value.find_first_not_of("0123456789") == std::string::npos, "Expected integer for " + option);
      int n = std::stoi(value);
      if (option == "--track") {
        require(n >= 1 && n <= kMaxTracks, "Choose a track in 1..256");
        filter.track = n - 1;
      } else if (option == "--limit")
        filter.limit = n;
      else
        filter.offset = n;
    } else
      throw std::invalid_argument("Unknown doctor option " + option);
  }
  previewChanges(session, edit, proposal, version);
  require(session.waitForSamples(60000), "Timed out loading media");
  auto result = checkReport(session, filter);
  result["preview"] = edit || proposal || version;
  if (proposal) result["proposal_id"] = *proposal;
  if (version) result["version_id"] = *version;
  return result;
}
void isolatePattern(Session& s, const std::optional<std::string>& pattern) {
  if (!pattern) return;
  std::string error;
  if (!s.setSong(soloPattern(s.song(), *pattern), "Pattern preview", error)) throw std::invalid_argument(error);
}
json compareCommand(Module& module, Session& s, const std::vector<std::string>& args) {
  require(args.size() >= 3 && !args[2].empty(), "Choose a local reference file");
  ListenRange range;
  double offset = 0;
  const auto path = s.resolveSample(args[2]);
  const auto rev = s.revision();
  std::optional<std::string> edit, proposal, version, mix, pattern;
  std::set<std::string> used;
  for (std::size_t i = 3; i < args.size(); i += 2) {
    const auto& key = args[i];
    require(i + 1 < args.size() && used.insert(key).second, "Missing or duplicate option " + key);
    const auto& value = args[i + 1];
    if (key == "--revision")
      require(value == rev, "Revision conflict · read the project again");
    else if (key == "--edit")
      edit = value;
    else if (key == "--proposal")
      proposal = value;
    else if (key == "--version")
      version = value;
    else if (key == "--mix")
      mix = value;
    else if (key == "--pattern")
      pattern = value;
    else if (key == "--offset" || key == "--from" || key == "--bars") {
      std::size_t pos;
      auto n = std::stod(value, &pos);
      require(pos == value.size() && std::isfinite(n) && n >= 0, "Expected a non-negative number for " + key);
      if (key == "--offset") {
        require(n < 86400, "Reference offset must be less than 24 hours");
        offset = n;
      } else {
        require(n == std::floor(n) && n < kMaxSongRows, "Choose a whole song row or bar count");
        if (key == "--from")
          range.from = static_cast<int>(n);
        else
          range.bars = static_cast<int>(n);
      }
    } else
      throw std::invalid_argument("Unknown comparison option " + key);
  }
  previewChanges(s, edit, proposal, version);
  isolatePattern(s, pattern);
  if (mix) s.recallMix(*mix);
  auto result = referenceReport(compareReference(makeReference(module, s, range), path, offset));
  result["project"] = s.name();
  result["revision"] = rev;
  result["written"] = false;
  result["preview"] = bool(edit || proposal || version || mix || pattern);
  result["file"] = args[2];
  if (mix) result["mix_name"] = *mix;
  if (pattern) result["isolated_pattern"] = *pattern;
  if (proposal) result["proposal_id"] = *proposal;
  if (version) result["version_id"] = *version;
  return result;
}

// Tracks play recordings of themselves, made here, until something about them changes.
json freezeCommand(Session& s, const std::vector<std::string>& args) {
  const bool thaw = args[0] == "unfreeze";
  require(args.size() >= 3, "Which tracks? Give their numbers, or --all");
  std::vector<int> tracks;
  bool all = false;
  for (std::size_t i = 2; i < args.size(); ++i) {
    if (args[i] == "--all") {
      all = true;
      continue;
    }
    int track = 0;
    const auto end = args[i].data() + args[i].size();
    const auto read = std::from_chars(args[i].data(), end, track);
    require(read.ec == std::errc{} && read.ptr == end, "Expected a track number, not " + args[i]);
    requireTrack(track - 1, s.trackCount());
    if (std::find(tracks.begin(), tracks.end(), track - 1) == tracks.end()) tracks.push_back(track - 1);
  }
  require(all == tracks.empty(), "Give track numbers or --all, not both");
  if (all)
    for (int t = 0; t < s.trackCount(); ++t) tracks.push_back(t);
  json skipped = json::array(), done = json::array();
  std::vector<FreezeJob> jobs;
  bool changed = false;
  for (const int t : tracks) {
    if (thaw) {
      if (s.track(t).frozen.file.empty()) continue;
      s.setFrozen(t, {});
      done.push_back(t + 1);
      changed = true;
    } else if (const auto why = s.freezeProblem(t); !why.empty()) {
      require(all, "Track " + std::to_string(t + 1) + ": " + why);
      if (s.track(t).engine != EngineType::None) skipped.push_back({{"track", t + 1}, {"why", why}});
    } else if (s.freezeState(t) != Session::Freeze::On)
      jobs.push_back(planFreeze(s, t));
    else
      done.push_back(t + 1);
  }
  const auto renderer = std::filesystem::read_symlink("/proc/self/exe");
  const auto folder = s.paths().projectDir(s.name());
  std::vector<FrozenAudio> made(jobs.size());
  std::vector<std::string> failed(jobs.size());
  std::atomic<std::size_t> next = 0;
  std::atomic<bool> cancel = false;
  {
    std::vector<std::jthread> workers;
    const auto count = std::min<std::size_t>({jobs.size(), 8, std::max(1u, std::thread::hardware_concurrency() / 2)});
    for (std::size_t w = 0; w < count; ++w)
      workers.emplace_back([&] {
        for (std::size_t i; (i = next++) < jobs.size();) try {
            made[i] = renderFreeze(renderer, s.name(), folder, jobs[i], cancel);
          } catch (const std::exception& e) {
            failed[i] = e.what();
          }
      });
  }
  for (std::size_t i = 0; i < jobs.size(); ++i) {
    if (!failed[i].empty()) {
      skipped.push_back({{"track", jobs[i].track + 1}, {"why", failed[i]}});
      continue;
    }
    s.setFrozen(jobs[i].track, made[i]);
    done.push_back(jobs[i].track + 1);
    changed = true;
  }
  std::string error;
  editName = thaw ? "Unfreeze tracks" : "Freeze tracks";
  if (changed && !s.save(error)) throw std::runtime_error(error);
  if (changed) pruneFrozen(s);
  std::sort(done.begin(), done.end());
  json out = {{"project", s.name()}, {thaw ? "unfrozen" : "frozen", done}, {"written", changed}, {"revision", s.revision()}};
  if (!skipped.empty()) out["skipped"] = std::move(skipped);
  return out;
}
json timelineCommand(Session& session, const std::vector<std::string>& args) {
  TimelineQuery q;
  std::set<std::string> used;
  std::optional<std::string> edit, proposal, version, pattern;
  for (std::size_t i = 2; i < args.size(); i += 2) {
    const auto& option = args[i];
    require(i + 1 < args.size(), "Missing value for " + option);
    const auto& value = args[i + 1];
    require(option == "--param" || used.insert(option).second, "Duplicate option " + option);
    if (option == "--revision")
      require(!value.empty() && value == session.revision(), "Revision conflict · read the project again");
    else if (option == "--edit")
      edit = value;
    else if (option == "--proposal")
      proposal = value;
    else if (option == "--version")
      version = value;
    else if (option == "--pattern")
      pattern = value;
    else if (option == "--param")
      q.params.push_back(value);
    else if (option == "--kind") {
      using Kind = TimelineQuery::Kind;
      if (value == "note")
        q.kind = Kind::Note;
      else if (value == "cut")
        q.kind = Kind::Cut;
      else if (value == "section")
        q.kind = Kind::Section;
      else if (value == "clip")
        q.kind = Kind::Clip;
      else
        require(value == "all", "Choose all, section, note, cut or clip");
    } else if (option == "--track" || option == "--limit" || option == "--offset" || option == "--overview") {
      std::size_t pos = 0;
      int n = std::stoi(value, &pos);
      require(pos == value.size() && n >= 0, "Expected non-negative integer for " + option);
      if (option == "--overview") {
        require(n >= 1 && n <= 256, "Choose 1..256 columns");
        q.overview = n;
      } else if (option == "--track") {
        require(n >= 1 && n <= kMaxTracks, "Choose a track in 1..256");
        q.track = n - 1;
      } else if (option == "--limit")
        q.limit = n;
      else
        q.offset = n;
    } else if (option == "--from" || option == "--end" || option == "--at") {
      std::size_t pos = 0;
      double n = std::stod(value, &pos);
      require(pos == value.size() && std::isfinite(n), "Expected a row for " + option);
      if (option == "--from")
        q.from = n;
      else if (option == "--end")
        q.end = n;
      else
        q.at = n;
    } else
      throw std::invalid_argument("Unknown timeline option " + option);
  }
  if (q.overview)
    for (const auto* name : {"--at", "--kind", "--param", "--offset", "--limit"})
      require(!used.contains(name), "--overview and " + std::string(name) + " cannot be combined");
  if (q.at)
    for (const auto* name : {"--kind", "--from", "--end", "--offset", "--limit"})
      require(!used.contains(name), "--at and " + std::string(name) + " cannot be combined");
  previewChanges(session, edit, proposal, version);
  isolatePattern(session, pattern);
  require(session.waitForSamples(60000), "Timed out loading media");
  auto result = queryTimeline(session, q);
  result["preview"] = edit || proposal || version || pattern;
  if (pattern) result["isolated_pattern"] = *pattern;
  if (proposal) result["proposal_id"] = *proposal;
  if (version) result["version_id"] = *version;
  return result;
}

// Resolve referenced files relative to the source project before moving it
// into Studio. Never modify the source project or its media.
void importDocument(Session& session, const std::string& path) {
  namespace fs = std::filesystem;
  auto project = readEdit(path);
  const auto dir = path == "-" ? fs::current_path() : fs::absolute(path).parent_path();
  auto expand = [&](json& object, const char* key) {
    if (!object.contains(key) || !object.at(key).is_string()) return;
    if (std::string_view(key) == "sample" && builtinDrum(object.at(key).get_ref<const std::string&>())) return;
    auto file = expandHome(object.at(key).get<std::string>());
    if (!file.empty() && !file.is_absolute()) object[key] = (dir / file).lexically_normal().string();
  };
  if (project.contains("tracks"))
    for (auto& track : project["tracks"]) {
      if (track.contains("sampler")) {
        expand(track["sampler"], "sample");
        if (track["sampler"].contains("zones"))
          for (auto& zone : track["sampler"]["zones"]) expand(zone, "sample");
      }
      if (track.contains("drum") && track["drum"].contains("pads"))
        for (auto& pad : track["drum"]["pads"]) expand(pad, "sample");
    }
  if (project.contains("song") && project["song"].contains("clips"))
    for (auto& clip : project["song"]["clips"]) expand(clip, "file");
  if (project.contains("song") && project["song"].contains("patterns"))
    for (auto& pattern : project["song"]["patterns"])
      if (pattern.contains("clips"))
        for (auto& clip : pattern["clips"]) expand(clip, "file");
  std::string error;
  if (!session.fromJson(project.dump(), error)) throw std::invalid_argument(error);
}

json stretchCommand(Session& s, const std::vector<std::string>& args, bool dry) {
  std::string error;
  const auto& name = args[1];
  openProject(s, name);
  int order = -1, index = -1;
  std::optional<bool> visible, fine;
  bool formants = false;
  double rows = 0, pitch = 0;
  std::set<std::string> used;
  for (std::size_t i = 2; i < args.size(); ++i) {
    const auto& key = args[i];
    require(used.insert(key).second, "Repeated stretch option " + key);
    if (key == "--song") continue;
    if (key == "--formants") {
      formants = true;
      continue;
    }
    require(i + 1 < args.size(), "Missing value for " + key);
    const auto& value = args[++i];
    if (key == "--revision")
      require(!value.empty() && value == s.revision(), "Revision conflict · read the project again");
    else if (key == "--quality") {
      require(value == "fast" || value == "fine", "Choose fast or fine quality");
      fine = value == "fine";
    } else if (key == "--source") {
      require(value == "visible" || value == "window", "Choose window or visible source");
      visible = value == "visible";
    } else if (key == "--clip" || key == "--order") {
      std::size_t pos = 0;
      int n = std::stoi(value, &pos);
      require(n >= 0 && pos == value.size(), "Choose a zero-based index for " + key);
      if (key == "--clip")
        index = n;
      else
        order = n;
    } else if (key == "--rows" || key == "--pitch") {
      std::size_t pos = 0;
      const auto n = std::stod(value, &pos);
      require(std::isfinite(n) && pos == value.size(), "Choose a number for " + key);
      if (key == "--rows") {
        require(n > 0, "Choose a positive duration in rows");
        rows = n;
      } else
        pitch = n;
    } else
      throw std::invalid_argument("Unknown stretch option " + key);
  }
  const auto& song = s.song();
  const bool whole = used.contains("--song");
  require(whole != (order >= 0) && order < static_cast<int>(song.order.size()),
          "Choose either --song or a valid zero-based --order");
  const auto& p = song.patterns.at(song.index(song.order[std::max(order, 0)].pattern));
  const auto& clips = whole ? song.clips : p.clips;
  require(index >= 0 && index < static_cast<int>(clips.size()), "Supply a valid zero-based --clip");
  auto settings = initialStretch(clips[index], whole ? song.totalRows() : p.rows);
  settings.visible = visible.value_or(settings.visible);
  settings.fine = fine.value_or(settings.fine);
  settings.formants = formants;
  settings.pitch = pitch;
  if (rows > 0) settings.rows = rows;
  require(s.waitForSamples(60000), "Timed out waiting for clip audio");
  const auto plan = planStretch(s, order, index, settings);
  json info = {{"pattern", plan.pattern},
               {"order", order},
               {"clip", index},
               {"source_file", plan.before.file},
               {"source", settings.visible ? "visible" : "window"},
               {"quality", settings.fine ? "fine" : "fast"},
               {"pitch", settings.pitch},
               {"formants", settings.formants},
               {"rows", settings.rows},
               {"ratio", plan.ratio()},
               {"input_frames", plan.inputFrames},
               {"output_frames", plan.outputFrames},
               {"sample_rate", kSampleRate}};
  info["scope"] = whole ? "song" : "pattern";
  if (whole) {
    info.erase("pattern");
    info.erase("order");
  }
  if (!dry) {
    StretchProgress progress;
    auto result = stretchAudio(plan, progress);
    require(!s.changedOnDisk(), "Project changed during stretch · read the project again");
    StretchFile file(s.paths().projectDir(name) / "samples", *result.sample);
    applyStretch(s, plan, file);
    if (!s.save(error)) throw std::runtime_error(error + " · audio kept at samples/" + file.name());
    info["file"] = "samples/" + file.name();
    info["engine"] = result.engine;
    info["rendered_frames"] = result.rendered;
    info["peak"] = result.sample->peak;
  }
  return {{"project", name}, {"revision", s.revision()}, {"written", !dry}, {"stretch", std::move(info)}};
}

json midiExchange(Session& session, const std::vector<std::string>& args, bool dry) {
  require(args.size() >= 3, "Expected project and MIDI file");
  const auto name = args[1];
  const auto path = expandHome(args[2]);
  const bool reading = args[0] == "midi-import";
  require(!dry || reading, "--dry-run is for MIDI import");
  bool append = false;
  MidiInOptions in;
  MidiOutOptions out;
  std::string revision;
  for (std::size_t i = 3; i < args.size(); ++i) {
    const auto& key = args[i];
    if (key == "--append" && reading) {
      append = true;
      continue;
    }
    if (key == "--empty" && reading) {
      in.instruments = false;
      continue;
    }
    if (key == "--cc") {
      in.controllers = out.controllers = true;
      continue;
    }
    if (key == "--no-expression") {
      in.expression = out.expression = false;
      continue;
    }
    require(i + 1 < args.size(), "missing value for " + key);
    const auto& value = args[++i];
    if (key == "--revision") {
      require(!value.empty(), "empty revision");
      revision = value;
      continue;
    }
    std::size_t pos = 0;
    const int n = std::stoi(value, &pos);
    require(pos == value.size(), "expected integer for " + key);
    if (key == "--channel" && reading) {
      require(n >= 1 && n <= 16, "channel must be 1..16");
      in.channel = n - 1;
    } else if (key == "--track") {
      require(n >= 1 && n <= kMaxTracks, "track must be 1..256");
      in.track = out.track = n - 1;
    } else if (key == "--grid" && reading) {
      require(n > 0, "grid must be positive");
      in.rowsPerBeat = n;
    } else if (key == "--rows" && reading) {
      require(n > 0, "pattern length must be positive");
      in.patternRows = n;
    } else if (key == "--from" && !reading)
      out.from = n;
    else if (key == "--end" && !reading) {
      require(n > 0, "end must be positive");
      out.end = n;
    } else
      throw std::invalid_argument("unknown MIDI option: " + key);
  }
  std::string error;
  if (!reading || append) {
    openProject(session, name);
  } else {
    require(!std::filesystem::exists(session.paths().projectFile(name)), "project exists, use --append or a new name");
    session.newProject(name);
  }
  require(revision.empty() || revision == session.revision(), "revision conflict, read the project again");
  MidiReport report;
  json result;
  if (reading) {
    auto before = json::parse(session.toJson());
    report = importMidiFile(session, path, in);
    require(session.waitForSamples(60000), "timed out loading project media");
    auto changes = summarizeProject(before, json::parse(session.toJson()));
    if (!dry && !session.save(error)) throw std::runtime_error(error);
    result = describeSession(session);
    result["changes"] = std::move(changes);
    result["written"] = !dry;
  } else {
    report = exportMidiFile(session, path, out);
    result = {
        {"project", name}, {"revision", session.revision()}, {"files", {path.string()}}, {"warnings", json::array()}};
  }
  for (const auto& w : report.warnings) result["warnings"].push_back(w);
  auto routes = json::array();
  for (const auto& r : report.routes)
    routes.push_back(
        {{"channel", r.channel + 1}, {"track", r.track + 1}, {"notes", r.notes}, {"installed_plaits", r.installed}});
  result["midi"] = {{"first_order", report.firstOrder},
                    {"patterns", report.patterns},
                    {"rows", report.rows},
                    {"notes", report.notes},
                    {"cc_events", report.ccEvents()},
                    {"bend_events", report.bends},
                    {"pressure_events", report.pressure},
                    {"controls", report.controls},
                    {"routes", std::move(routes)}};
  return result;
}

// Ask the open program where the player is, or play a passage for them to hear.
json liveCommand(const Paths& paths, const std::vector<std::string>& args) {
  json request = {{"cmd", "state"}};
  std::size_t i = 2;
  if (args.size() > 2 && !args[2].starts_with("--")) {
    require(args[2] == "play" || args[2] == "stop" || args[2] == "show", "Expected live NAME [play|stop|show]");
    request["cmd"] = args[2];
    i = 3;
  }
  for (; i < args.size(); ++i) {
    const auto key = args[i];
    if (key == "--loop") {
      request["loop"] = true;
      continue;
    }
    require((key == "--row" || key == "--end" || key == "--track") && i + 1 < args.size(),
            "Use --row N, --end N, --track N or --loop");
    const auto& value = args[++i];
    require(!value.empty() && value.size() < 7 && value.find_first_not_of("0123456789") == std::string::npos,
            "Expected integer for " + key);
    request[key.substr(2)] = std::stoi(value);
  }
  auto reply = live::ask(paths, args[1], request);
  if (!reply) return {{"project", args[1]}, {"open", false}};
  if (reply->contains("document")) (*reply)["revision"] = revisionOf(reply->at("document").get<std::string>());
  reply->erase("document");
  reply->erase("ok");
  (*reply)["open"] = true;
  return *reply;
}

// One line for each control: its value, then what it can be.
json shortSpecs(const json& full) {
  auto number = [](const json& v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.5g", v.get<double>());
    return std::string(text);
  };
  json out = json::object();
  for (const auto& [key, field] : full.items()) {
    auto line = number(field.contains("value") ? field.at("value") : field.at("default")) + " · ";
    if (field.contains("choices")) {
      int i = 0;
      for (const auto& choice : field.at("choices")) line += (i ? " " : "") + std::to_string(i) + "=" + choice.get<std::string>(), ++i;
    } else if (field.at("curve") == "toggle")
      line += "0 or 1";
    else
      line += number(field.at("min")) + ".." + number(field.at("max")) + (field.at("unit") == "" ? "" : " " + field.at("unit").get<std::string>());
    out[key] = std::move(line);
  }
  return out;
}

json run(std::vector<std::string> args) {
  auto paths = Paths::defaults();
  if (args.at(0) == "params" || args.at(0) == "catalog")
    if (auto flag = std::find(args.begin(), args.end(), "--short"); flag != args.end()) {
      args.erase(flag);
      return shortSpecs(run(args));
    }
  const auto command = args.at(0);
  if (command == "sounds") return soundCatalog(paths, args);
  if (command == "patches") return patchCatalog(paths, args);
  if (command == "setups") {
    if (args.size() == 1) return setupCatalog();
    require(args.size() == 3 && args[1] == "--id" && !args[2].empty(), "Use setups or setups --id ID");
    return setupCatalog(args[2]);
  }
  if (command == "kits") {
    if (args.size() == 1) return kitCatalog();
    require(args.size() == 3 && args[1] == "--id" && !args[2].empty(), "Use kits or kits --id ID");
    return kitCatalog(args[2]);
  }
  if (command == "samples" || command == "multisamples" || command == "phrases" || command == "scan-samples" || command == "tag-sample") return sampleCommand(paths, args);
  if (command == "capabilities" && args.size() == 1) return capabilities();
  if (command == "schema" && args.size() > 1 && std::erase(args, "--short")) return schemaLines(args.size() == 1 ? "edit" : args.at(1));
  if (command == "schema" && args.size() <= 2) return schema(args.size() == 1 ? "edit" : args[1]);
  if (command == "catalog" && args.size() == 2) return descriptor(args[1]);
  if ((command == "effect-presets" || command == "effects") && args.size() == 1) {
    json all = json::object();
    for (int i = 1; i < kEffectTypes; ++i) {
      const auto type = static_cast<EffectType>(i);
      const auto presets = effectCatalog(type);
      for (const auto& [id, preset] : presets.items())
        if (id != "default") all[effectKey(type)][id] = preset.value("description", "");
    }
    return all;
  }
  if (command == "effect-presets" && args.size() == 2) {
    const auto type = effectFromKey(args[1].c_str());
    if (type == EffectType::None || args[1] != effectKey(type))
      throw std::invalid_argument("effect-presets expects an effect ID");
    return effectCatalog(type);
  }
  if (command == "harmony" && args.size() == 1) return harmonyCatalog();
  if (command == "chord") {
    require(args.size() >= 2 && args.size() % 2 == 0,
            "expected a chord symbol and optional key, scale, voicing, octave or inversion");
    Song song;
    auto& h = song.harmony;
    std::string voicing = "close";
    int inversion = 0;
    for (std::size_t i = 2; i < args.size(); i += 2) {
      const auto& value = args[i + 1];
      if (args[i] == "--key")
        h.key = parsePitchClass(value);
      else if (args[i] == "--scale")
        h.scale = value;
      else if (args[i] == "--voicing")
        voicing = value;
      else if (args[i] == "--inversion" || args[i] == "--octave") {
        std::size_t used = 0;
        const int n = std::stoi(value, &used);
        require(used == value.size(), "expected integer");
        if (args[i] == "--inversion")
          inversion = n;
        else
          h.octave = n;
      } else
        throw std::invalid_argument("unknown chord option " + args[i]);
    }
    auto chord = chordFromSymbol(h, args[1]);
    chord.voicing = voicing;
    chord.inversion = inversion;
    h.draft = {chord};
    validateHarmony(h);
    auto voice = voiceChord(h, chord);
    auto saved = writeSong(song).at("harmony").at("draft").at(0);
    return {{"name", voice.name},
            {"degree", voice.degree},
            {"feel", voice.feel},
            {"pitches", voice.pitches},
            {"intervals", chordIntervals(h, chord)},
            {"tone_pads", tonePads(h, chord)},
            {"chord", saved},
            {"key", h.key},
            {"scale", h.scale},
            {"octave", h.octave}};
  }
  if (command == "identify") {
    require(args.size() > 1 && args.size() <= 129, "identify needs held MIDI notes (0..127)");
    std::vector<int> notes;
    for (std::size_t i = 1; i < args.size(); ++i) {
      std::size_t used = 0;
      const int n = std::stoi(args[i], &used);
      require(n >= 0 && n <= 127 && used == args[i].size(), "invalid MIDI note: " + args[i]);
      notes.push_back(n);
    }
    json chords = json::array(), keys = json::array();
    for (const auto& m : identifyChord(notes)) {
      chords.push_back(
          {{"name", m.name}, {"quality", m.quality}, {"root", m.root}, {"bass", m.bass}, {"omit_fifth", m.omitFifth}});
    }
    for (const auto& m : identifyScales(notes)) {
      keys.push_back({{"key", m.key}, {"scale", m.scale}, {"outside", m.outside}});
      if (keys.size() == 12) break;
    }
    return {{"matches", chords}, {"scale_matches", keys}};
  }
  auto module = std::make_unique<Module>();
  std::vector<std::string> configWarnings;
  Config config;
  config.previousSaves = Config::load(paths.configFile, configWarnings).previousSaves;
  Session s(*module, paths, config);
  s.setBackground(true);
  if (command == "find-chords") return chordSearchCommand(s, args);
  if (command == "list" && args.size() == 1) return {{"projects", s.listProjects()}};
  // ION_SONG_FULL=1: edits always answer with the whole project description.
  const char* wanted = std::getenv("ION_SONG_FULL");
  bool dry = false, full = wanted && std::string_view(wanted) == "1";
  if (args.size() > 2) dry = std::erase(args, "--dry-run") > 0;
  if (args.back() == "--full" && command != "read-chords") {
    full = true;
    args.pop_back();
  }
  require(args.size() >= 2, "expected a project name; see ion-song --help");
  const auto name = args[1];
  require(validProjectName(name), "invalid project name");
  if (command == "live") return liveCommand(paths, args);
  if (command == "history" || command == "checkpoint" || command == "version" || command == "restore" ||
      command == "fork-version")
    return versionCommand(s, args, dry);
  if (command == "stretch") return stretchCommand(s, args, dry);
  if (command == "midi-import" || command == "midi-export") return midiExchange(s, args, dry);
  const bool importing = command == "import";
  const bool creating = command == "new" || importing;
  const bool proposing = command == "propose";
  const bool editing = command == "apply" || creating || proposing;
  require(!dry || editing || command == "print" || command == "balance", "--dry-run requires new, apply, propose, print or balance");
  std::string error;
  if (creating) {
    require(!std::filesystem::exists(paths.projectFile(name)) && !s.hasRecovery(name), "project already exists");
    s.newProject(name);
  } else
    openProject(s, name, command != "propose" && command != "proposal" && command != "proposals");
  if (command == "print") {
    auto request = readPrintRequest(args);
    const auto revision = s.revision();
    require(!request.revision || *request.revision == revision, "Revision changed · inspect the project again");
    previewChanges(s, request.edit, request.proposal, request.version);
    return printCommand(*module, s, request, revision, dry);
  }
  if (command == "freeze" || command == "unfreeze") return freezeCommand(s, args);
  if (command == "compare") return compareCommand(*module, s, args);
  if (command == "save-sound") return storeSound(s,args);
  if (command == "timeline") return timelineCommand(s, args);
  if (command == "brief" || command == "chart" || command == "parts" || command == "steps" || command == "read-chords" || command == "groove" || command == "next-chords") return musicReport(s, args);
  if (command == "cues") return cueCommand(s, args);
  if (command == "doctor") return doctorCommand(s, args);
  if (command == "media") return mediaCommand(s, args);
  if (command == "takes") {
    json fields = json::object();
    for (std::size_t i = 2; i < args.size(); i += 2) {
      require(i + 1 < args.size() && args[i].starts_with("--"), "Expected --option value");
      const auto field = args[i].substr(2);
      require(!fields.contains(field), "Repeated option " + args[i]);
      if (field == "pattern" || field == "file" || field == "revision")
        fields[field] = args[i + 1];
      else if (field == "order" || field == "repeat" || field == "row" || field == "track") {
        const auto& v = args[i + 1];
        require(!v.empty() && v.find_first_not_of("0123456789") == std::string::npos,
                "Expected integer for " + args[i]);
        fields[field] = std::stoi(v);
      } else
        throw std::invalid_argument("Unknown take option " + args[i]);
    }
    return takeReport(s, fields);
  }
  if (command == "read") return readProject(s, args);
  if (command == "inspect" && args.size() == 4 && args[2] == "--version") {
    previewChanges(s, {}, {}, args[3]);
    require(s.waitForSamples(60000), "Timed out loading media");
    auto out = describeSession(s);
    out["version_id"] = args[3];
    return out;
  }
  if (command == "inspect" && args.size() == 4 && args[2] == "--proposal") {
    previewChanges(s, {}, args[3]);
    require(s.waitForSamples(60000), "Timed out loading media");
    auto out = describeSession(s);
    out["proposal_id"] = args[3];
    return out;
  }
  if (command == "proposals") {
    require(args.size() == 2 || (args.size() == 3 && args[2] == "--archived"), "Expected NAME [--archived]");
    auto rows = json::array();
    for (const auto& info : listProposals(s, args.size() == 3)) rows.push_back(proposalSummary(info));
    return {{"project", name}, {"revision", s.revision()}, {"proposals", std::move(rows)}};
  }
  if (command == "proposal") {
    require(args.size() >= 3, "Expected NAME ID [--edit] [--details]");
    std::set<std::string> flags;
    for (std::size_t i = 3; i < args.size(); ++i)
      require((args[i] == "--edit" || args[i] == "--details") && flags.insert(args[i]).second,
              "Expected NAME ID [--edit] [--details]");
    const auto review = s.reviewProposal(args[2]);
    require(review.proposal(), review.error);
    json result = {{"project", name},
                   {"revision", s.revision()},
                   {"proposal", proposalSummary(review.proposal()->info)},
                   {"changes", review.changes},
                   {"conflicts", review.conflicts},
                   {"ready", review.ready()},
                   {"recovery", s.hasRecovery(name)}};
    if (!review.error.empty()) result["reason"] = review.error;
    if (flags.contains("--edit")) result["edit"] = parseDocument(review.proposal()->edit());
    if (flags.contains("--details")) {
      auto before = review.ready() ? std::string_view(review.previewDocument(false)) : review.proposal()->base();
      auto after = review.ready() ? std::string_view(review.previewDocument(true)) : review.proposal()->proposed();
      result["details"] = detailProject(parseDocument(before), parseDocument(after));
    }
    return result;
  }
  if (command == "mixes") {
    require(args.size() == 2 || args.size() == 3, "expected project name and optional mix name");
    return {
        {"project", name}, {"revision", s.revision()}, {"mixes", describeMixes(s, args.size() == 3 ? args[2] : "")}};
  }
  if (command == "fork" || command == "collect" || importing) {
    if (importing) {
      require(args.size() == 3 || (args.size() == 4 && args[3] == "--collect"),
              "expected project.json and optional --collect");
      importDocument(s, args[2]);
    }
    if (command == "fork") {
      require(args.size() == 3 && args[2] != name, "expected a new project name");
      if (!s.saveAs(args[2], error)) throw std::runtime_error(error);
    }
    int copied = 0;
    std::string collection;
    if (command == "collect") {
      require(args.size() == 2 || (args.size() == 4 && args[2] == "--revision"),
              "collect accepts an optional --revision TOKEN");
      if (args.size() == 4) require(args[3] == s.revision(), "revision conflict, read the project again");
    }
    if (!dry && (command == "collect" || (importing && args.size() == 4))) {
      copied = s.collectSamples(collection);
      if (copied < 0) throw std::runtime_error(collection);
    }
    require(s.waitForSamples(60000), "timed out loading media");
    if (!dry && command != "fork" && !s.save(error)) throw std::runtime_error(error);
    auto out = describeSession(s);
    out["copied"] = copied;
    out["written"] = !dry;
    if (!collection.empty()) out["warnings"].push_back(collection);
    return out;
  }
  if (command == "listen" || command == "balance") {
    // --edit previews a change, as for analyze.
    std::vector<std::string> rest(args.begin() + 2, args.end());
    if (const auto at = std::find(rest.begin(), rest.end(), "--edit"); at != rest.end() && command == "listen") {
      require(at + 1 != rest.end(), "missing value after --edit");
      previewChanges(s, *(at + 1), std::nullopt);
      rest.erase(at, at + 2);
    }
    require(s.waitForSamples(120000), "Timed out loading media");
    return listenCommand(*module, s, rest, command == "balance", dry);
  }
  if (command == "render" || command == "analyze") {
    BounceOptions b;
    std::optional<std::string> mix, edit, proposal, version, pattern;
    b.analyze = command == "analyze";
    if (!b.analyze) {
      require(args.size() >= 3, "expected output WAV path");
      b.output = expandHome(args[2]);
    }
    std::set<std::string> keys;
    for (std::size_t i = b.analyze ? 2 : 3; i < args.size(); i += 2) {
      require(i + 1 < args.size(), "missing value for " + args[i]);
      const auto& key = args[i];
      const auto& str = args[i + 1];
      require(keys.insert(key).second, "Duplicate export option " + key);
      if (key == "--stems" && !b.analyze) {
        require(!str.empty(), "Missing stems directory");
        b.stems = expandHome(str);
        continue;
      }
      if (key == "--sources" && !b.analyze) {
        require(!str.empty(), "Missing source directory");
        b.sources = expandHome(str);
        continue;
      }
      if (key == "--revision") {
        require(str == s.revision(), "revision changed before export");
        continue;
      }
      if (key == "--mix") {
        mix = str;
        continue;
      }
      if (key == "--pattern") {
        pattern = str;
        continue;
      }
      if (key == "--spectrum") {
        for (int scope = 0; scope < kScopeCount; ++scope)
          if (scopeKey(scope) == str) b.spectrum = scope;
        require(b.spectrum >= 0, "Choose a spectrum scope such as master, track1, group1, delay or reverb");
        continue;
      }
      if (key == "--edit") {
        edit = str;
        continue;
      }
      if (key == "--proposal") {
        proposal = str;
        continue;
      }
      if (key == "--version") {
        version = str;
        continue;
      }
      std::size_t used = 0;
      double n = std::stod(str, &used);
      require(used == str.size() && std::isfinite(n), "invalid number for " + key);
      if (key == "--tail")
        b.tail = n;
      else if (key == "--target")
        b.target = n;
      else if (key == "--peak")
        b.peak = n;
      else {
        require(n >= 0 && n <= kMaxSongRows && std::round(n) == n, "expected integer for " + key);
        if (key == "--profile") {
          require(n >= 1 && n <= kMaxProfileColumns, "profile must have 1..256 columns");
          b.profile = static_cast<int>(n);
        } else if (key == "--bits" && !b.analyze)
          b.bits = static_cast<int>(n);
        else if (key == "--from")
          b.from = static_cast<int>(n);
        else if (key == "--end")
          b.end = static_cast<int>(n);
        else
          throw std::invalid_argument("unknown export option: " + key);
      }
    }
    b.capOnly = keys.contains("--peak") && !b.target;
    require(!keys.contains("--end") || b.end > 0, "End row must exceed the first row");
    previewChanges(s, edit, proposal, version);
    isolatePattern(s, pattern);
    if (mix) s.recallMix(*mix);
    auto result = bounce(*module, s, b);
    auto db = [](float linear) {
      return linear > 0 ? json(20. * std::log10(static_cast<double>(linear))) : json(nullptr);
    };
    auto lu = [](float v) { return v <= -100 ? json(nullptr) : json(v); };
    auto location = [](BounceLocation where) -> json {
      return {{"row", where.row}, {"frame", where.frame}, {"seconds", where.frame / kSampleRate}, {"tail", where.tail}};
    };
    json levels = json::array();
    for (const auto& ch : result.levels) {
      auto label = ch.scope < kMaxTracks ? s.song().names[ch.scope] : scopeLabel(ch.scope);
      if (isGroup(ch.scope) && !s.song().groupNames[ch.scope - kFirstGroup].empty())
        label = s.song().groupNames[ch.scope - kFirstGroup];
      levels.push_back({{"scope", scopeKey(ch.scope)},
                        {"name", label},
                        {"sample_peak_dbfs", db(ch.peak)},
                        {"rms_dbfs", db(ch.rms)},
                        {"correlation", ch.peak ? json(ch.correlation) : json(nullptr)},
                        {"peak_at", ch.peak ? location(ch.where) : json(nullptr)}});
    }
    json dynamics = json::array();
    for (const auto& range : result.dynamics) {
      static constexpr const char* bands[] = {"low", "mid", "high"};
      dynamics.push_back(
          {{"scope", scopeKey(range.scope)},
           {"slot", range.slot < 0 ? json(nullptr) : json(range.slot + 1)},
           {"type", range.type},
           {"band", range.type == "multiband" ? json(bands[range.band]) : json(nullptr)},
           {"key_peak_dbfs", range.keyPeak <= -119 ? json(nullptr) : json(range.keyPeak)},
           {"cut_db", range.cut},
           {"lift_db", range.lift},
           {"mean_db", range.mean},
           {"active_fraction", range.active},
           {"strongest_at", std::max(range.cut, range.lift) > 0 ? location(range.where) : json(nullptr)}});
    }
    json report = {{"project", s.name()},
                   {"revision", s.revision()},
                   {"mix", mix ? json(*mix) : json(nullptr)},
                   {"preview_edit", edit.has_value()},
                   {"isolated_pattern", pattern ? json(*pattern) : json(nullptr)},
                   {"proposal_id", proposal ? json(*proposal) : json(nullptr)},
                   {"version_id", version ? json(*version) : json(nullptr)},
                   {"frames", result.frames},
                   {"from", result.from},
                   {"end", result.end},
                   {"sample_rate", kSampleRate},
                   {"gain_db", result.gain},
                   {"integrated_lufs", lu(result.integrated)},
                   {"lra_lu", result.range < 0 ? json(nullptr) : json(result.range)},
                   {"max_momentary_lufs", lu(result.maxMomentary)},
                   {"max_short_term_lufs", lu(result.maxShort)},
                   {"plr_db", result.integrated > -100 && result.truePeak > 0
                                  ? json(20. * std::log10(static_cast<double>(result.truePeak)) - result.integrated)
                                  : json(nullptr)},
                   {"input_integrated_lufs", lu(result.inputIntegrated)},
                   {"input_estimated_dbtp", db(result.inputPeak)},
                   {"sample_peak_dbfs", db(result.samplePeak)},
                   {"sample_peak_at", result.samplePeak > 0 ? location(result.sampleAt) : json(nullptr)},
                   {"estimated_dbtp", db(result.truePeak)},
                   {"true_peak_at", result.truePeak > 0 ? location(result.trueAt) : json(nullptr)},
                   {"max_reduction_db", result.reduction},
                   {"max_reduction_at", result.reduction > 0 ? location(result.limiterAt) : json(nullptr)},
                   {"dynamics", std::move(dynamics)},
                   {"dynamics_interval_frames", kBlockSize},
                   {"levels", std::move(levels)},
                   {"files", result.paths},
                   {"warnings", result.warnings}};
    if (!result.profile.empty()) {
      auto& profile = report["profile"] = json::array();
      for (const auto& col : result.profile)
        profile.push_back({{"from_frame", col.first},
                           {"end_frame", col.end},
                           {"from_row", col.firstRow},
                           {"end_row", col.endRow},
                           {"sample_peak_dbfs", db(col.peak)},
                           {"peak_at", col.peak > 0 ? location(col.peakAt) : json(nullptr)},
                           {"rms_dbfs", db(col.rms)},
                           {"left_dbfs", db(col.left)},
                           {"right_dbfs", db(col.right)},
                           {"correlation", col.correlation ? json(*col.correlation) : json(nullptr)},
                           {"max_momentary_lufs", lu(col.momentary)},
                           {"max_short_term_lufs", lu(col.shortTerm)},
                           {"max_reduction_db", col.reduction},
                           {"reduction_at", col.reduction > 0 ? location(col.limiterAt) : json(nullptr)}});
    }
    if (result.spectrum) report["spectrum"] = spectralLevels(b.spectrum, *result.spectrum);
    return report;
  }
  json before, request;
  if (editing) {
    before = json::parse(s.toJson());
    if (proposing) {
      require(args.size() == 4 || (args.size() == 6 && args[4] == "--message"),
              "Expected NAME TITLE EDIT.json|- [--message TEXT]");
      request = readEdit(args[3]);
      applyEdit(s, request);
    } else {
      require(args.size() == 3 || (creating && args.size() == 2), "expected an edit file or - for stdin");
      if (args.size() == 3) {
        const auto edit = readEdit(args[2]);
        editName = edit.is_object() ? edit.value("label", editName) : editName;
        applyEdit(s, edit);
      }
    }
  }
  if (command == "params" && args.size() <= 3) return catalog(s, args.size() == 3 ? args[2] : "");
  if (command == "song" && args.size() == 2) return writeSong(s.song());
  if (command == "show" && args.size() == 2) return json::parse(s.savedDocument());
  require(s.waitForSamples(60000), "timed out loading media");
  if (editing) {
    auto check = s.timeline(s.song());
    for (const auto& warning : check->warnings)
      if (warning.starts_with("Unresolved automation") || warning.starts_with("Automation outside"))
        throw std::runtime_error(warning);
    auto changes = summarizeProject(before, json::parse(s.toJson()));
    if (proposing) {
      auto packet = submitProposal(s, before, request, args[2], args.size() == 6 ? args[5] : "", dry);
      auto out = describeSession(s);
      out["changes"] = std::move(changes);
      out["written"] = false;
      out["proposal"] = proposalSummary(packet.info);
      out["submitted"] = packet.created;
      out["dry_run"] = dry;
      out["recovery"] = s.hasRecovery(name);
      return out;
    }
    std::set<std::string> ordered;
    std::set<std::tuple<int, int, int>> heard;
    for (const auto& o : s.song().order) ordered.insert(o.pattern);
    for (const auto& p : s.song().patterns)
      if (ordered.contains(p.id))
        for (const auto& n : p.notes) heard.insert({n.row, n.track, n.note});
    // Notes left behind in a pattern nothing plays, rather than copied out of it.
    for (const auto& pattern : s.song().patterns)
      if (!ordered.contains(pattern.id))
        if (std::any_of(pattern.notes.begin(), pattern.notes.end(),
                        [&](const Note& n) { return !heard.contains({n.row, n.track, n.note}); }))
          check->warnings.push_back("Pattern " + pattern.id + " has music but isn't in the order, so it won't play");
    if (!dry && !s.save(error)) throw std::runtime_error(error);
    json out;
    if (full) out = describeSession(s);
    else
      out = {{"project", name},
             {"revision", s.revision()},
             {"path", paths.projectFile(name).string()},
             {"rows", s.song().totalRows()},
             {"seconds", static_cast<double>(check->duration()) / kSampleRate},
             {"warnings", json::array()}};
    for (const auto& warning : check->warnings)
      if (auto& list = out["warnings"]; std::find(list.begin(), list.end(), warning) == list.end()) list.push_back(warning);
    out["changes"] = std::move(changes);
    out["written"] = !dry;
    return out;
  }
  require((command == "inspect" || command == "validate") && args.size() == 2,
          "unknown arguments; see ion-song --help");
  auto out = describeSession(s);
  if (command == "validate") out["valid"] = out["warnings"].empty();
  return out;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc == 4 && std::string_view(argv[1]) == "--comparison-worker") return ion::listenWorker(argv[2], argv[3]);
  if (argc > 2 && std::string_view(argv[1]) == "--compact" && std::string_view(argv[2]) == "--help") --argc, ++argv;
  if (argc < 2 || std::string_view(argv[1]) == "--help" || std::string_view(argv[1]) == "-h") {
    std::cout << usage;
    return argc < 2 ? 2 : 0;
  }
  try {
    bool compact = argc >= 3 && std::string_view(argv[1]) == "--compact";
    // COMMAND --help: only its own lines.
    if (const std::string_view last = argv[argc - 1]; argc > 2 && (last == "--help" || last == "-h")) {
      const std::string command = std::string("ion-song ") + argv[compact ? 2 : 1];
      std::istringstream lines(usage);
      bool mine = false, any = false;
      for (std::string line; std::getline(lines, line);) {
        if (!line.starts_with(" ")) mine = line.starts_with(command) && (line.size() == command.size() || line[command.size()] == ' ');
        if (mine) std::cout << line << '\n', any = true;
      }
      if (any) return 0;
      throw std::invalid_argument("There is no command of its own called " + command.substr(9) + "; see ion-song --help");
    }
    auto result = run({argv + (compact ? 2 : 1), argv + argc});
    if (result.is_object() && !liveState.is_null() && !result.contains("open"))
      result["open_in_program"] = {{"row", liveState["row"]}, {"track", liveState["track"]}, {"screen", liveState["screen"]},
                                   {"playing", liveState["playing"]}, {"unsaved", liveState["unsaved"]}};
    if (result.is_object() && recovered) result["included_autosave"] = true;
    std::cout << result.dump(compact ? -1 : 2) << '\n';
    return result.is_object() && !result.value("valid", true) ? 1 : 0;
  } catch (const std::exception& e) {
    std::cerr << json{{"error", e.what()}}.dump(-1, ' ', false, json::error_handler_t::replace) << '\n';
    return 2;
  }
}
