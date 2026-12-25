#include "ui/guide.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <sstream>

#include "core/version.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
enum Group { Here, Screens, Studio, Keys };
constexpr std::array<const char*, 4> names = {"Here", "Screens", "Studio", "Input"};
std::string lower(std::string text) {
  for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}
}  // namespace

void Guide::open(const Hints& local, bool search, int gateMs) {
  rows_.clear();
  auto add = [&](int group, const Hints& hints) {
    for (const auto& h : hints) {
      if (h.key == "?" || h.key == "^K") continue;
      auto action = group == Keys ? std::nullopt : hintKey(h.key);
      rows_.push_back({group, h, lower(h.key + " " + h.label), action});
    }
  };
  add(Here, local);
  add(Screens, {
                   {"S", "Tracker · sequence notes, steps and blocks"},
                   {"A", "Arrange · patterns, tempo, swing and MIDI import"},
                   {"C", "Chords · explore scales, voicings and drafts"},
                   {"U", "Automation · curves for the focused control"},
                   {"D", "Audio clips · place, trim and reverse"},
                   {"M", "Mixer · faders, sends, EQ and spectrum (z)"},
                   {"B", "Bus and mastering · j Reference · loudness and width"},
                   {"F", "Effects · EQ and inserts"},
                   {"E", "Export · analyze, render WAV, stems or MIDI"},
                   {"T", "Tracks · choose engines and MIDI channels"},
                   {"I", "Instrument · edit synth, drums or samples"},
                   {"O", "Modulation · assign LFO routes"},
                   {"R", "Record · capture audio and review takes"},
                   {"L", "Library · projects, sounds and banks"},
                   {",", "Settings · controller and keyboard"},
                   {"~", "MIDI monitor · check incoming messages"},
               });
  add(Studio, {
                  {"F2", "Pattern pool · explore, compare and combine tracks"},
                  {"^N", "Cues and notes · mark passages, assign tasks and reply"},
                  {"^B", "Samples · Sampler, Drum Sampler and audio clips"},
                  {"^O", "MIDI output · external synth, CC knobs and clock"},
                  {"^E", "Metronome and count-in · level, accent, beat split"},
                  {"^L", "Toggle click throughout playback"},
                  {"^W", "Count in and record a pattern with MIDI"},
                  {"F5", "Play from start"},
                  {"F6", "Play from cursor"},
                  {"F7", "Loop pattern"},
                  {"F8", "Stop transport"},
                  {"F10", "Toggle external MIDI clock sync"},
                  {"F11", "Previous cue · Ctrl+Left"},
                  {"F12", "Next cue · Ctrl+Right"},
                  {"p", "Panic · release all notes"},
                  {"m", "Mute selected strip"},
                  {"s", "Solo selected track"},
                  {"l", "Learn MIDI CC for the focused control"},
                  {"v", "Modulate focused control with LFO 1"},
                  {"^S", "Save project"},
                  {"W", "Save project as a copy"},
                  {"^Z", "Undo"},
                  {"^Y", "Redo"},
                  {"^G", "Review and merge external changes"},
                  {"^T", "Versions · checkpoints, earlier saves and recovery"},
                  {"^D", "Project doctor · silence, voice limits, media and automation"},
                  {"^P", "Agent proposals · inbox and archive"},
                  {"^R", "Reload a clean project from disk"},
                  {"`", "Play on the computer keyboard"},
                  {"q", "Quit"},
              });
  add(Keys, {
                {"1 – 8", "Select track outside pad and note entry modes"},
                {"↑ ↓ ← →", "Move or adjust a value · Shift for larger steps"},
                {"Tab", "Switch panes or fields"},
                {"⏎", "Open or edit"},
                {"Esc", "Cancel or go back"},
                {"Space", "Audition the selection or control playback"},
                {"^", "Hold Ctrl with the indicated key"},
                {"^U", "Clear a prompt or search field"},
                {"click", "Select a row or use a tab or shortcut"},
                {"double-click", "Open or edit a selected item"},
                {"wheel", "Scroll a list or change a value"},
                {"drag", "Adjust a value or selection"},
                {"`", "Piano mode · " + std::to_string(gateMs) + " ms key gate"},
                {"Z S X D C…", "Piano · lower row from C"},
                {"Q 2 W 3 E…", "Piano · upper octave"},
                {"[ ]", "Piano · change octave"},
                {"\\", "Piano · velocity 64, 100 or 127"},
                {"drums", "Piano · Z row starts on pad 1 in octave 1"},
                {"Esc", "Leave piano or tracker write mode"},
            });
  turn(search || local.empty() ? Screens : Here);
  typing_ = search;
}

void Guide::turn(int tab) {
  tab_ = (tab + static_cast<int>(names.size())) % static_cast<int>(names.size());
  selected_ = 0;
  search_.clear();
  typing_ = false;
  update();
}

int Guide::page(int height) {
  return std::clamp(height - 10, 1, 25);
}

void Guide::update() {
  view_.clear();
  std::istringstream input(lower(search_));
  std::vector<std::string> words;
  for (std::string word; input >> word;) words.push_back(word);
  for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
    const auto& row = rows_[i];
    if (words.empty()) {
      if (row.group != tab_) continue;
    } else if (!std::all_of(words.begin(), words.end(),
                            [&](const auto& word) { return row.query.find(word) != std::string::npos; }))
      continue;
    view_.push_back(i);
  }
  if (!words.empty()) {
    const auto first = words.front();
    auto score = [&](int i) {
      const auto& row = rows_[i];
      return (row.action ? 0 : 4) + (lower(row.hint.label).starts_with(first) ? 0 : 2) + (row.group == Here ? 0 : 1);
    };
    std::stable_sort(view_.begin(), view_.end(), [&](int a, int b) { return score(a) < score(b); });
  }
  selected_ = 0;
}

Guide::Result Guide::handle(const Event& e, int height) {
  if (e == Event::Escape || e == Event::F1 || e == Event::CtrlK || e == Event::Character('?') ||
      (!typing_ && (e == Event::Character('q') || e == Event::Character('~'))))
    return {true, false, {}};
  if (e == Event::Return) {
    if (view_.empty()) return {};
    const auto& row = rows_[view_[selected_]];
    return {row.action.has_value(), row.group != Here, row.action};
  }
  if (e == Event::ArrowDown)
    ++selected_;
  else if (e == Event::ArrowUp)
    --selected_;
  else if (e == Event::PageDown)
    selected_ += page(height);
  else if (e == Event::PageUp)
    selected_ -= page(height);
  else if (e == Event::Home)
    selected_ = 0;
  else if (e == Event::End)
    selected_ = static_cast<int>(view_.size()) - 1;
  else if (e == Event::Tab || e == Event::ArrowRight)
    turn(tab_ + 1);
  else if (e == Event::TabReverse || e == Event::ArrowLeft)
    turn(tab_ - 1);
  else if (e == Event::CtrlU || e == Event::Backspace) {
    if (e == Event::CtrlU)
      search_.clear();
    else
      eraseGlyph(search_);
    update();
  } else if (e.is_character()) {
    if ((typing_ || e != Event::Character('/')) && search_.size() < 80) search_ += e.character();
    typing_ = true;
    update();
  }
  selected_ = std::clamp(selected_, 0, std::max(0, static_cast<int>(view_.size()) - 1));
  return {};
}

Element Guide::render(Context& c) {
  const bool wide = c.width >= 112 && c.height >= 24;
  const int width = std::max(c.width - (wide ? 39 : 2), 28);
  const int count = static_cast<int>(view_.size());
  const int visible = page(c.height);
  const int first = std::clamp(selected_ - visible / 2, 0, std::max(0, count - visible));
  Elements tabs;
  for (int i = 0; i < static_cast<int>(names.size()); ++i) {
    bool on = search_.empty() && tab_ == i;
    auto button = badge(names[i], on ? palette::lilac : palette::dim, on);
    tabs.push_back(c.item(button, [this, i](Context&) { turn(i); }, {}, std::nullopt));
    tabs.push_back(text(" "));
  }
  tabs.push_back(filler());
  tabs.push_back(text(std::to_string(count ? selected_ + 1 : 0) + " / " + std::to_string(count) + " ") |
                 color(palette::dim));
  auto search = hbox({text(" / ") | color(palette::accent) | bold,
                      text(typing_ ? fitTail(search_, width - 9) : "Find by action, screen or key") |
                          color(typing_ ? palette::text : palette::dim),
                      text(" ") | bgcolor(typing_ ? palette::accent : palette::surface), filler()}) |
                bgcolor(palette::surface);
  Elements body = {hbox(tabs), c.item(search, [this](Context&) { typing_ = true; }, {}, std::nullopt), separator()};
  if (!count) body.push_back(text(" No matches · Ctrl+U clears the search") | color(palette::dim));
  int keyWidth = width >= 60 ? 15 : 10;
  int groupWidth = !search_.empty() && width >= 63 ? 9 : 0;
  for (int i = first; i < std::min(first + visible, count); ++i) {
    const auto& row = rows_[view_[i]];
    const bool on = i == selected_;
    Elements cols = {
        text(on ? " › " : "   ") | color(palette::accent),
        text(fit(row.hint.key, keyWidth - 1)) | color(palette::value) | bold | size(WIDTH, EQUAL, keyWidth),
        text(fit(row.hint.label, width - keyWidth - groupWidth - 6)) | color(on ? palette::accent : palette::text),
        filler()};
    if (groupWidth) cols.push_back(text(names[row.group]) | color(palette::dim) | size(WIDTH, EQUAL, groupWidth));
    cols.push_back(text(row.action ? " ↵ " : "   ") | color(on ? palette::lilac : palette::faint));
    body.push_back(c.item(hbox(cols) | bgcolor(on ? palette::raised : palette::bg), [this, i](Context&) {
      selected_ = std::clamp(i, 0, std::max(0, static_cast<int>(view_.size()) - 1));
    }));
  }
  for (int i = std::max(count, 1); i < visible; ++i) body.push_back(text(""));
  body.push_back(filler());
  const auto action = count && rows_[view_[selected_]].action.has_value();
  body.push_back(separator());
  body.push_back(hbox({text(" ↑↓ Move   Tab Page   ") | color(palette::dim),
                       text(action ? "Enter Run" : "Reference") | color(action ? palette::value : palette::dim),
                       filler(), text("Esc Close ") | color(palette::dim)}));
  auto left = pane("Help · Ctrl+K search", vbox(body), true) | flex;
  if (!wide) return left;
  Elements tips;
  auto section = [&](std::string title, const Hints& keys) {
    tips.push_back(text(" " + title) | color(palette::lilac) | bold);
    for (auto& h : keys)
      tips.push_back(hbox(
          {text(" " + h.key) | color(palette::value) | size(WIDTH, EQUAL, 10), text(h.label) | color(palette::text)}));
  };
  section("Transport",
          {{"F5", "From the start"}, {"F6", "From cursor"}, {"F7", "Loop pattern"}, {"F8", "Stop anywhere"}});
  tips.push_back(text(""));
  section("Project", {{"Ctrl+S", "Save"},
                      {"Ctrl+Z", "Undo"},
                      {"Ctrl+Y", "Redo"},
                      {"Ctrl+G", "Review external edits"},
                      {"Ctrl+P", "Agent proposals"}});
  tips.push_back(text(""));
  section("Using the guide",
          {{"/", "Search all pages"}, {"Tab", "Next page"}, {"↵", "Runnable command"}, {"^", "Hold Ctrl"}});
  tips.push_back(filler());
  tips.push_back(text(" Ion Studio " + std::string(versionNumber())) | color(palette::dim));
  return hbox({left, pane("Quick reference", vbox(tips), false) | size(WIDTH, EQUAL, 37)});
}
}  // namespace ion::ui
