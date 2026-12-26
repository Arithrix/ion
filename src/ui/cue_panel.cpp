#include "ui/cue_panel.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <ftxui/screen/string.hpp>
#include <sstream>

#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
constexpr std::array<const char*, 5> tabs{"All", "Open", "Markers", "Done", "Inbox"};
constexpr std::array<const char*, 5> statuses{"", "open", "marker", "done", ""};
std::string state(const Cue& cue) {
  return cue.status == "open" ? "Open" : cue.status == "done" ? "Done" : "Mark";
}
Color tint(const Cue& cue) {
  return cue.status == "open" ? palette::accent : cue.status == "done" ? palette::green : palette::lilac;
}
std::string address(const Song& song, int n) {
  if (n < 0) return "Inbox";
  const int beat = n / song.rowsPerBeat;
  return padded(beat / song.beatsPerBar + 1, 3) + "." + padded(beat % song.beatsPerBar + 1) + "." +
         padded(n % song.rowsPerBeat);
}
std::string numbers(const Cue& c) {
  if (c.row < 0) return {};
  return std::to_string(c.row) + (c.end ? " " + std::to_string(c.end) : "");
}
bool readRows(const std::string& raw, int& row, int& end) {
  std::istringstream in(raw);
  int start = -1, until = 0;
  if (!(in >> start) || start < 0) return false;
  in >> std::ws;
  if (!in.eof()) {
    if (!(in >> until) || until <= start) return false;
    in >> std::ws;
    if (!in.eof()) return false;
  }
  row = start;
  end = until;
  return true;
}
std::string strip(const Cue& cue) {
  return cue.track < 0 ? "Mix" : "T" + std::to_string(cue.track + 1);
}
}  // namespace

void CuePanel::open(Context& ctx) {
  *this = {};
  ctx.cursor.sync(ctx.session);
  anchor_ = ctx.cursor.global(ctx.session);
  refresh(ctx);
  seek(ctx, focus(ctx));
}
int CuePanel::focus(Context& ctx) const {
  const auto& tr = ctx.module.transport();
  const int row = tr.playing.load() && !tr.preview.load() ? tr.global.load() : anchor_;
  return std::clamp(row, 0, ctx.session.song().totalRows() - 1);
}
const Cue* CuePanel::current(Context& ctx) const {
  if (rows_.empty()) return nullptr;
  return &ctx.session.song().cues[rows_[index_]];
}
void CuePanel::choose(Context& ctx, int n) {
  index_ = std::clamp(n, 0, std::max(0, static_cast<int>(rows_.size()) - 1));
  auto item = current(ctx);
  selected_ = item ? item->id : "";
  pendingDelete_.clear();
  scroll_ = 0;
}
void CuePanel::seek(Context& ctx, int row) {
  const auto& song = ctx.session.song();
  int best = 0, gap = kMaxSongRows + 1;
  for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
    const auto& cue = song.cues[rows_[i]];
    if (cue.row < 0) continue;
    const int delta = cueAt(cue, row) ? 0 : std::abs(row - cue.row);
    if (delta < gap) {
      best = i;
      gap = delta;
    }
  }
  choose(ctx, best);
}
void CuePanel::refresh(Context& ctx, bool force) {
  auto version = ctx.session.songVersion();
  if (!force && seen_.lock() == version) return;
  seen_ = version;
  rows_.clear();
  CueFilter f;
  if (track_) f.track = ctx.track;
  f.status = statuses[page_];
  f.inbox = page_ == 4;
  f.query = field_ == Field::Search ? input_ : query_;
  int at = index_;
  for (int i = 0; i < static_cast<int>(version->cues.size()); ++i) {
    const auto& cue = version->cues[i];
    if (!matchesCue(cue, f)) continue;
    if (cue.id == selected_) at = static_cast<int>(rows_.size());
    rows_.push_back(i);
  }
  choose(ctx, at);
}

void CuePanel::edit(Context& ctx, Cue cue, const std::string& label, bool erase) {
  auto list = ctx.session.song().cues;
  const auto at = std::find_if(list.begin(), list.end(), [&](const auto& c) { return c.id == cue.id; });
  if (erase) {
    if (at == list.end()) return;
    list.erase(at);
  } else if (at == list.end())
    list.push_back(cue);
  else
    *at = cue;
  std::string error;
  if (!ctx.session.setCues(std::move(list), "Cues · " + label, error)) {
    notice_ = error;
    return;
  }
  const bool replied = field_ == Field::Reply;
  field_ = Field::None;
  if (!erase) selected_ = cue.id;
  refresh(ctx, true);
  if (!erase && selected_ != cue.id) {
    page_ = 0;
    query_.clear();
    track_ = false;
    selected_ = cue.id;
    refresh(ctx, true);
  }
  if (replied) scroll_ = 100000;
  notice_ = label + " · Ctrl+Z undoes";
}
void CuePanel::add(Context& ctx, std::string title, bool task, int row) {
  Cue c{newCueId(ctx.session.song()), std::move(title), task ? "open" : "marker", row};
  if (task && row >= 0) c.track = ctx.track;
  edit(ctx, std::move(c), task ? "Task added" : "Marker added");
}
void CuePanel::prompt(Context& ctx, Field f, std::string initial) {
  field_ = f;
  recordedRow_ = focus(ctx);
  input_ = std::move(initial);
  notice_.clear();
}
std::string CuePanel::promptLabel() const {
  switch (field_) {
    case Field::Marker:
      return "Marker at row " + std::to_string(recordedRow_);
    case Field::Task:
      return "Task at row " + std::to_string(recordedRow_);
    case Field::Inbox:
      return "Inbox task";
    case Field::Reply:
      return "Reply as Player";
    case Field::Search:
      return "Search cues";
    case Field::Owner:
      return "Owner";
    case Field::Detail:
      return "Details";
    case Field::Title:
      return "Title";
    case Field::Position:
      return "Start [end exclusive]";
    case Field::None:
      return "";
  }
  return "";
}
void CuePanel::submit(Context& ctx) {
  if (field_ == Field::Search) {
    query_ = input_;
    field_ = Field::None;
    refresh(ctx, true);
    return;
  }
  if (field_ == Field::Marker || field_ == Field::Task || field_ == Field::Inbox) {
    add(ctx, input_, field_ != Field::Marker, field_ == Field::Inbox ? -1 : recordedRow_);
    return;
  }
  auto ptr = current(ctx);
  if (!ptr) {
    field_ = Field::None;
    return;
  }
  Cue cue = *ptr;
  switch (field_) {
    case Field::Title:
      cue.title = input_;
      break;
    case Field::Owner:
      cue.owner = input_;
      break;
    case Field::Detail:
      cue.detail = input_;
      break;
    case Field::Reply:
      cue.replies.push_back({"Player", input_});
      break;
    case Field::Position:
      if (!readRows(input_, cue.row, cue.end)) {
        notice_ = "Use the first row, then an optional exclusive end";
        return;
      }
      break;
    default:
      return;
  }
  edit(ctx, std::move(cue), field_ == Field::Reply ? "Reply added" : "Cue updated");
}
void CuePanel::play(Context& ctx, bool loop) {
  const auto* item = current(ctx);
  if (!item || item->row < 0) {
    notice_ = "Choose a positioned cue";
    return;
  }
  const int start = item->row;
  const auto& song = ctx.session.song();
  auto loc = locateCue(song, start);
  const int end = item->end ? item->end : song.startRow(loc.order, loc.repeat + 1);
  PlayRequest req{start, LoopMode::Range, start, end};
  req.cycles = loop ? 0 : 1;
  ctx.session.play(req);
  started_ = true;
  notice_ = std::string(loop ? "Looping " : "Playing ") + std::to_string(start) + "–" + std::to_string(end - 1) +
            " · F8 stops";
}

bool CuePanel::handle(Context& ctx, const Event& e) {
  refresh(ctx);
  auto key = [&](char c) { return e == Event::Character(c); };
  if (editing()) {
    if (e == Event::Escape) {
      field_ = Field::None;
      notice_.clear();
      refresh(ctx, true);
    } else if (e == Event::Return)
      submit(ctx);
    else {
      if (e == Event::Backspace)
        eraseGlyph(input_);
      else if (e == Event::CtrlU)
        input_.clear();
      else if (e.is_character()) {
        if (input_.size() + e.character().size() > kCueText) {
          notice_ = "Up to 512 bytes";
          return true;
        }
        input_ += e.character();
      } else
        return true;
      notice_.clear();
      if (field_ == Field::Search) refresh(ctx, true);
    }
    return true;
  }
  if (briefing_) {
    if (e == Event::Escape || e == Event::Return || key('B')) {
      briefing_ = false;
      scroll_ = 0;
    } else if (key('p'))
      ctx.session.panic();
    else if (e == Event::ArrowDown || e == Event::PageDown)
      ++scroll_;
    else if (e == Event::ArrowUp || e == Event::PageUp)
      scroll_ = std::max(0, scroll_ - 1);
    return true;
  }
  if (key('?') || e == Event::F1) {
    help_ = !help_;
    return true;
  }
  if (help_) {
    if (e == Event::Escape)
      help_ = false;
    else if (e == Event::ArrowDown || e == Event::PageDown)
      ++scroll_;
    else if (e == Event::ArrowUp || e == Event::PageUp)
      scroll_ = std::max(0, scroll_ - 1);
    return true;
  }
  if (e == Event::Escape || e == Event::CtrlN) {
    if (started_) ctx.session.stop();
    return false;
  }
  const bool erase = key('x') || e == Event::Delete;
  if (!erase) pendingDelete_.clear();
  notice_.clear();
  auto* ptr = current(ctx);
  if (key('B')) {
    briefing_ = true;
    recordedRow_ = focus(ctx);
    scroll_ = 0;
    return true;
  }
  if (e == Event::Tab || e == Event::TabReverse) {
    page_ = (page_ + (e == Event::Tab ? 1 : 4)) % 5;
    index_ = 0;
    refresh(ctx, true);
  } else if (key('t')) {
    track_ = !track_;
    refresh(ctx, true);
  } else if (key('/'))
    prompt(ctx, Field::Search, query_);
  else if (key('c')) {
    page_ = 0;
    track_ = false;
    query_.clear();
    refresh(ctx, true);
  } else if (key('f'))
    seek(ctx, focus(ctx));
  else if (e == Event::ArrowUp || e == Event::ArrowDown || e == Event::Home || e == Event::End || e == Event::PageUp ||
           e == Event::PageDown) {
    const int delta = e == Event::ArrowDown ? 1 : e == Event::ArrowUp ? -1 : e == Event::PageUp ? -8 : 8;
    choose(ctx, e == Event::Home ? 0 : e == Event::End ? kMaxCues : index_ + delta);
  } else if (key('n'))
    prompt(ctx, Field::Marker);
  else if (key('a'))
    prompt(ctx, Field::Task);
  else if (key('i'))
    prompt(ctx, Field::Inbox);
  else if (key('m'))
    add(ctx, "Marker " + newCueId(ctx.session.song()).substr(4), false, focus(ctx));
  else if (key('p'))
    ctx.session.panic();
  else if (key(' ') || key('l')) {
    if (key(' ') && ctx.module.transport().playing.load()) {
      ctx.session.stop();
      started_ = false;
    } else
      play(ctx, key('l'));
  } else if (!ptr) {
    notice_ = "n marker · a task · i inbox · c clear filters";
  } else if (key('r'))
    prompt(ctx, Field::Title, ptr->title);
  else if (key('o'))
    prompt(ctx, Field::Owner, ptr->owner);
  else if (key('e'))
    prompt(ctx, Field::Detail, ptr->detail);
  else if (key('y')) {
    if (ptr->replies.size() >= kCueReplies)
      notice_ = "Thread full · add a follow-up task";
    else
      prompt(ctx, Field::Reply);
  } else if (key('g'))
    prompt(ctx, Field::Position, numbers(*ptr));
  else if (key('j') || key('k'))
    scroll_ = std::max(0, scroll_ + (key('k') ? -1 : 1));
  else if (e == Event::Return || key('S') || key('A') || key('D') || key('U')) {
    if (ptr->row < 0) {
      notice_ = "Inbox item · [ pins it here · g enters a position";
      return true;
    }
    const auto at = locateCue(ctx.session.song(), ptr->row);
    ctx.cursor.order = at.order;
    ctx.cursor.repeat = at.repeat;
    ctx.cursor.row = at.local;
    ctx.cursor.follow = false;
    if (ptr->track >= 0) ctx.track = ptr->track;
    destination = key('A')   ? ScreenId::Arrange
                  : key('D') ? ScreenId::Clips
                  : key('U') ? ScreenId::Automation
                             : ScreenId::Tracker;
    ctx.flash = "Cue · " + ptr->title + " · follow off";
    return false;
  } else if (erase) {
    if (pendingDelete_ == ptr->id)
      edit(ctx, *ptr, "Cue removed", true);
    else {
      pendingDelete_ = ptr->id;
      notice_ = "x again removes this cue and every reply";
    }
  } else {
    auto cue = *ptr;
    if (key('d'))
      cue.status = cue.status == "done" ? "open" : "done";
    else if (key('b'))
      cue.status = cue.status == "marker" ? "open" : "marker";
    else if (key('u')) {
      cue.row = -1;
      cue.end = 0;
    } else if (key('[')) {
      const int n = focus(ctx);
      cue.end = cue.end ? std::min(ctx.session.song().totalRows(), n + cue.end - cue.row) : 0;
      cue.row = n;
    } else if (key(']')) {
      const int n = focus(ctx);
      if (cue.row < 0 || n < cue.row) {
        notice_ = "Pin a start first · [ sets it here";
        return true;
      }
      cue.end = n + 1;
    } else if (e == Event::Character('0') || trackKey(ctx, e))
      cue.track = trackKey(ctx, e).value_or(-1);
    else
      return true;
    edit(ctx, std::move(cue), "Cue updated");
  }
  return true;
}

Hints CuePanel::hints() const {
  if (editing()) return {{"⏎", "Keep"}, {"Esc", "Cancel"}, {"^U", "Clear"}, {"Backspace", "Erase"}};
  if (briefing_) return {{"^S", "Save project"}, {"↑↓", "Scroll"}, {"Esc", "Back"}};
  if (help_) return {{"↑↓", "Scroll"}, {"Esc", "Back"}};
  return {{"n", "Marker"}, {"a", "Task"}, {"y", "Reply"}, {"B", "Brief"},    {"Spc", "Hear"},
          {"l", "Loop"},   {"⏎", "Jump"}, {"?", "Keys"},  {"Tab", "Filter"}, {"i", "Inbox"},
          {"m", "Drop"},   {"g", "Rows"}, {"^Z", "Undo"}, {"Esc", "Close"}};
}

namespace {
using Line = std::pair<std::string, Color>;
void wrapParagraph(std::vector<Line>& out, const std::string& text, Color ink, int width) {
  std::istringstream words(text);
  std::string row, word;
  while (words >> word) {
    if (!row.empty() && string_width(row) + string_width(word) + 1 > width) {
      out.emplace_back(row, ink);
      row.clear();
    }
    if (!row.empty()) row += " ";
    if (string_width(word) > width) {
      for (auto& glyph : Utf8ToGlyphs(word)) {
        if (string_width(row) + string_width(glyph) > width) {
          out.emplace_back(row, ink);
          row.clear();
        }
        row += glyph;
      }
    } else
      row += word;
  }
  if (!row.empty()) out.emplace_back(row, ink);
}
}  // namespace
Element CuePanel::render(Context& ctx) {
  refresh(ctx);
  auto& song = ctx.session.song();
  const int w = std::max(35, ctx.width), h = std::max(10, ctx.height);
  const auto* cue = current(ctx);
  const auto dim = palette::dim, ink = palette::text, blue = palette::value, orange = palette::accent;
  auto tool = [&](char c, const std::string& name, Color color, bool lit = false) {
    auto element = badge(std::string(1, c) + " " + name, color, lit);
    return editing() ? element : ctx.button(element, Event::Character(c));
  };
  if (briefing_) {
    const auto& project = ctx.session.name();
    const bool unsaved = ctx.session.dirty() || ctx.session.savedDocument().empty();
    const int r = std::clamp(recordedRow_, 0, song.totalRows() - 1);
    const int start = cue ? cue->row : r;
    const int width = std::max(12, w - 6);
    std::vector<Line> lines;
    const auto line = [&](const std::string& value, Color tint_) { wrapParagraph(lines, value, tint_, width); };
    auto gap = [&]() { lines.emplace_back("", dim); };
    auto literal = [&](const std::string& value, Color hue) {
      // Project names are ASCII, including significant interior spaces.
      // Word wrapping would change the arguments in a copied command.
      for (size_t i = 0; i < value.size(); i += width) lines.emplace_back(value.substr(i, width), hue);
    };
    if (cue) line(cue->id + "   ·   " + strip(*cue) + "   ·   " + cue->title, orange);
    if (start >= 0) {
      const auto pos = locateCue(song, start);
      const auto& order = song.order.at(pos.order);
      int uses = 0;
      for (const auto& entry : song.order)
        if (entry.pattern == order.pattern) uses += entry.repeat;
      std::string location = "Row " + std::to_string(start);
      if (cue && cue->end) location += "–" + std::to_string(cue->end - 1);
      line(location + "   ·   " + order.pattern + "   ·   Section " + std::to_string(pos.order + 1) + "   ·   Pass " +
               std::to_string(pos.repeat + 1) + " of " + std::to_string(order.repeat),
           blue);
      if (uses > 1) line("Shared pattern · the brief prepares a copy for this pass.", palette::lilac);
    } else
      line("Inbox task · the brief opens at the start of the song.", blue);
    gap();
    if (project.empty()) {
      line("Save the project with a name first.", orange);
    } else {
      // Show only the validated project and cue identifiers in the suggested
      // request. Free text, including agent replies, stays in the project.
      const std::string request = cue ? "cue \"" + cue->id + "\"" : "row " + std::to_string(r);
      line("Ask your agent", palette::lilac);
      literal("Open ion project \"" + project + "\", " + request + ".", ink);
      line("Read the brief, check your changes and send a proposal for me to review.", ink);
      gap();
      line("From the Ion repository", palette::lilac);
      const std::string prefix = "./run song --compact brief ";
      const auto where = cue ? "--cue " + cue->id : "--at " + std::to_string(r);
      const auto command = prefix + "'" + project + "' " + where;
      if (static_cast<int>(command.size()) <= width)
        literal(command, blue);
      else {
        literal(prefix + "\\", blue);
        const size_t chunk = width - 4;
        for (size_t i = 0; i < project.size(); i += chunk)
          literal("'" + project.substr(i, chunk) + "'" + (i + chunk < project.size() ? "\\" : " \\"), blue);
        literal(where, blue);
      }
      gap();
      line("With a connected agent", palette::lilac);
      literal("ion_brief {\"project\":\"" + project + "\"," +
                  (cue ? "\"cue\":\"" + cue->id + "\"" : "\"at\":" + std::to_string(r)) + "}",
              blue);
      gap();
      line("After the agent proposes a change, close Cues and use Ctrl+P. Space compares the two versions.", dim);
    }
    const int count = static_cast<int>(lines.size());
    const int visible = std::max(1, h - 7);
    scroll_ = std::clamp(scroll_, 0, std::max(0, count - visible));
    Elements detail;
    for (int i = scroll_; i < std::min(count, scroll_ + visible); ++i)
      detail.push_back(text(" " + lines[i].first) | color(lines[i].second));
    detail.push_back(filler());
    const auto suffix = count > visible ? " · ↑↓ " + std::to_string(scroll_ + 1) + " / " + std::to_string(count) : "";
    const std::string status =
        unsaved ? "Ctrl+S saves these edits for the agent" : "Reads the saved project · nothing sent";
    return vbox({studioBar(ctx, "AGENT HANDOFF"),
                 pane(fit(project + suffix, w - 5), vbox(detail), palette::value) | flex,
                 hbox({text(" " + fit(status, w - 13)) | color(unsaved ? orange : palette::green), filler(),
                       tool('B', "Back", blue)})});
  }
  if (help_) {
    static constexpr std::array<const char*, 22> help{"n     Title a marker at the playhead or cursor",
                                                      "m     Drop an instant numbered marker",
                                                      "a     Open a task here on the current track",
                                                      "i     Add a project-wide task to the inbox",
                                                      "Tab   All, open, markers, done or inbox",
                                                      "/     Find words in titles, replies and notes",
                                                      "t c   Filter by strip or clear filters",
                                                      "↑ ↓   Select a cue      f  Nearest cue",
                                                      "j k   Scroll the thread",
                                                      "B     Get a brief for your agent",
                                                      "r e   Rename or edit details",
                                                      "o y   Set owner or reply as Player",
                                                      "d b   Done / open or marker / task",
                                                      "0–8   Whole mix or a single strip",
                                                      "g     Enter start and optional exclusive end",
                                                      "[ ]   Pin here or include this last row",
                                                      "u     Unpin to the inbox",
                                                      "Space Hear up to the range or repeat end",
                                                      "l     Loop      F8  Stop      Esc  Close",
                                                      "Enter Jump to tracker · A arrange · U curves · D audio",
                                                      "x x   Remove the whole conversation",
                                                      "^Z ^Y Undo / redo     ^S  Save"};
    const int maxLines = std::max(1, h - 5);
    scroll_ = std::clamp(scroll_, 0, std::max(0, static_cast<int>(help.size()) - maxLines));
    Elements list;
    for (int i = scroll_; i < std::min(scroll_ + maxLines, static_cast<int>(help.size())); ++i) {
      std::string head, line;
      int column = 0;
      for (const auto& glyph : Utf8ToGlyphs(help[i])) (column++ < 6 ? head : line) += glyph;
      list.push_back(
          hbox({text(" " + head) | color(orange), text(fit(line, w - 12)) | color(ink)}));
    }
    return vbox({studioBar(ctx, "CUES & NOTES"), pane("Keys · ↑↓ scroll", vbox(list), true),
                 text("  Agent replies and owner names are project text. Save to share.") | color(dim), filler()});
  }
  const int here = focus(ctx);
  const bool wide = w >= 104;
  const int count = static_cast<int>(rows_.size());
  const int left = std::clamp(w * 45 / 100, 23, std::max(23, w - 31));
  const int right = std::max(12, w - left - 4);
  const int visible = std::max(2, h - 10);
  const int start = std::clamp(index_ - visible / 2, 0, std::max(0, count - visible));
  Elements filters;
  for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
    const bool on = i == page_;
    auto label = badge(tabs[i], on ? blue : dim, on);
    filters.push_back(editing() ? label
                                : ctx.item(
                                      label,
                                      [this, i](Context& c) {
                                        page_ = i;
                                        refresh(c, true);
                                      },
                                      {}, std::nullopt));
  }
  filters.push_back(filler());
  filters.push_back(tool('t', track_ ? "T" + std::to_string(ctx.track + 1) : "All strips", blue, track_));
  if (w >= 74) filters.push_back(tool('/', query_.empty() ? "Search" : fit(query_, w - 64), orange, !query_.empty()));
  Elements list;
  if (!count) {
    list.push_back(filler());
    list.push_back(text(song.cues.empty() ? "  First cue" : "  No matches") | bold | color(blue));
    if (!song.cues.empty())
      list.push_back(tool('c', "Clear filters", orange));
    else {
      list.push_back(tool('n', "Name a marker", palette::lilac));
      list.push_back(tool('a', "Assign a task", orange));
      list.push_back(tool('i', "Inbox task", blue));
    }
  }
  for (int i = start; i < std::min(count, start + visible); ++i) {
    const auto& c = song.cues[rows_[i]];
    const bool selected = i == index_;
    auto row = hbox({text(cueAt(c, here) ? "▶"
                          : selected     ? "›"
                                         : " ") |
                         color(cueAt(c, here) ? palette::green : orange),
                     text(c.status == "done"   ? "✓ "
                          : c.status == "open" ? "○ "
                                               : "◆ ") |
                         color(tint(c)),
                     text(address(song, c.row)) | size(WIDTH, EQUAL, 10) | color(selected ? blue : dim),
                     text(fit(c.title, left - 18)) | color(selected ? orange : ink), filler(),
                     text(c.replies.empty() ? " " : "+") | color(blue)}) |
               bgcolor(selected ? palette::raised : palette::bg);
    list.push_back(editing() ? row : ctx.item(row, [this, i](Context& context) { choose(context, i); }));
  }
  list.push_back(filler());
  const auto listTitle = "Cues  " + std::to_string(count ? index_ + 1 : 0) + " / " + std::to_string(count);
  auto sidebar = pane(listTitle, vbox(list), true) | size(WIDTH, EQUAL, left);
  std::vector<Line> lines;
  std::string title = "Project handoff";
  if (cue) {
    title = state(*cue) + " · " + strip(*cue) + " · " + cue->id;
    wrapParagraph(lines, cue->title, tint(*cue), right);
    if (cue->row >= 0) {
      const auto at = locateCue(song, cue->row);
      auto pos = address(song, cue->row) + "  row " + std::to_string(cue->row);
      if (cue->end) pos += "–" + std::to_string(cue->end - 1) + "  (" + std::to_string(cue->end - cue->row) + " r)";
      wrapParagraph(lines, pos, blue, right);
      wrapParagraph(lines,
                    "Section " + std::to_string(at.order + 1) + " · pass " + std::to_string(at.repeat + 1) + " · " +
                        song.order[at.order].pattern + " / " + std::to_string(at.local),
                    dim, right);
    } else
      lines.emplace_back("Inbox · no timeline position", blue);
    if (!cue->owner.empty()) wrapParagraph(lines, "Owner  " + cue->owner, palette::lilac, right);
    if (!cue->detail.empty()) {
      lines.emplace_back("", dim);
      wrapParagraph(lines, cue->detail, ink, right);
    }
    for (const auto& reply : cue->replies) {
      lines.emplace_back("", dim);
      wrapParagraph(lines, reply.by, blue, right);
      wrapParagraph(lines, reply.text, ink, right);
    }
  } else {
    wrapParagraph(lines, "Mark a spot while you listen or leave a task for the next edit.", ink, right);
    lines.emplace_back("", dim);
    wrapParagraph(lines,
                  "The cue list stays in the project. An agent can read it and propose a reply alongside the edit.",
                  blue, right);
    lines.emplace_back("", dim);
    wrapParagraph(lines, "Ctrl+S saves · ? shows keys", dim, right);
  }
  const auto n = static_cast<int>(lines.size());
  scroll_ = std::clamp(scroll_, 0, std::max(0, n - visible));
  Elements details;
  for (int i = scroll_; i < std::min(scroll_ + visible, n); ++i)
    details.push_back(text(" " + fit(lines[i].first, right)) | color(lines[i].second));
  details.push_back(filler());
  if (n > visible)
    details.push_back(text(" j k  " + std::to_string(scroll_ + 1) + " / " + std::to_string(n)) | color(orange));
  auto thread = pane(fit(title, right - 1), vbox(details), false) | flex;
  Elements menu = {tool('m', "Drop", palette::lilac), tool('a', "Task", orange),
                   tool('i', "Inbox", blue),          filler(),
                   tool('e', "Details", blue),        tool('o', "Owner", dim),
                   tool('y', "Reply", blue),          tool('d', "Done", palette::green)};
  if (w >= 78) menu.push_back(tool('B', "Brief", palette::lilac));
  if (wide) {
    menu.push_back(tool('r', "Rename", dim));
    menu.push_back(tool('g', "Range", blue));
  }
  Elements body = {studioBar(ctx, "CUES & NOTES"), hbox(filters), hbox({sidebar, thread}) | flex};
  if (editing()) {
    auto name = promptLabel();
    body.push_back(
        hbox({badge(name, orange),
              text(" " + fitTail(input_, w - static_cast<int>(name.size()) - 8) + "▌") | color(ink), filler()}) |
        bgcolor(palette::raised));
    body.push_back(text(" " + fit(notice_.empty() ? "Enter keeps · Ctrl+U clears · Esc cancels" : notice_, w - 2)) |
                   color(notice_.empty() ? dim : palette::record));
  } else {
    body.push_back(hbox(menu));
    auto summary =
        " Here " + std::to_string(here) + "   [ Pin   ] Last row   g Range   0–8 Track   j k Scroll   ? Help";
    body.push_back(text(fit(notice_.empty() ? summary : " " + notice_, w - 1)) | color(notice_.empty() ? dim : orange));
  }
  return vbox(body);
}
}  // namespace ion::ui
