#include "ui/next_panel.h"

#include <algorithm>

#include "studio/chord_play.h"
#include "studio/polyphony.h"
#include "studio/voice_leading.h"
#include "ui/pitch_view.h"
#include "ui/studio.h"

namespace ion::ui {
namespace {
using namespace ftxui;
Event key(char n) {
  return Event::Character(n);
}
int wrap(int index, int size) {
  return (index % size + size) % size;
}
std::string colorName(ChordColor color) {
  constexpr const char* names[]{"Any size", "Simple", "4 notes", "Rich 5+", "Airy", "Tense"};
  return names[static_cast<int>(color)];
}
int need(const NextChoice& choice, bool pads) {
  return pads ? static_cast<int>(choice.result.voice.pitches.size()) : choice.need;
}
}  // namespace

void NextPanel::open(Context& c, int slot, bool backing) {
  request_ = {};
  const int count = static_cast<int>(c.session.song().harmony.draft.size());
  request_.replace = slot >= 0 || count >= kMaxDraftSlots;
  request_.index = slot >= 0 ? slot : request_.replace ? count - 1 : count;
  backing_ = backing;
  kept_ = -1;
  refresh(c);
}

void NextPanel::close(Context& c) {
  capture(c, false);
  c.session.stopSongPreview();
  version_.reset();
  list_ = {};
}

void NextPanel::capture(Context& c, bool enable) {
  if (!enable) {
    if (token_) c.session.captureInput(false);
    token_ = 0;
    return;
  }
  ensureChordInstrument(c);
  c.session.stopSongPreview();
  channel_ = c.session.track(c.track).channel;
  token_ = c.session.captureInput(true, channel_);
  refreshPads(c);
  c.flash = "Play the seven white keys from C · Enter keeps the selected chord";
}

void NextPanel::refreshPads(Context& c) {
  if (!token_) return;
  ChordPads bank{};
  const int page = index_ / 7 * 7;
  for (int i = 0; i < 7 && page + i < static_cast<int>(list_.choices.size()); ++i) {
    const auto& chord = list_.choices[page + i].result.voice.pitches;
    bank.keys[i].count = static_cast<uint8_t>(chord.size());
    std::copy(chord.begin(), chord.end(), bank.keys[i].pitches.begin());
  }
  c.session.setChordPads(token_, c.track, bank);
}

void NextPanel::refresh(Context& c) {
  c.session.stopSongPreview();
  playing_.clear();
  displayed_ = -1;
  tone_ = 0;
  index_ = 0;
  version_ = c.session.songVersion();
  error_.clear();
  try {
    list_ = nextChords(version_->harmony, request_, version_->rowsPerBeat);
    if (list_.choices.empty()) error_ = "No matching chords · k allows outside notes · 0 resets";
  } catch (const std::exception& ex) {
    list_ = {};
    list_.source = voiceDraft(version_->harmony);
    error_ = ex.what();
  }
  refreshPads(c);
}

void NextPanel::sync(Context& c) {
  auto version = c.session.songVersion();
  if (version == version_) return;
  if (version_ && version->harmony == version_->harmony && version->rowsPerBeat == version_->rowsPerBeat) {
    version_ = std::move(version);
    return;
  }
  int count = static_cast<int>(version->harmony.draft.size());
  bool atEnd = !request_.replace && request_.index == static_cast<int>(list_.source.size());
  if (count == 0)
    request_.replace = request_.keepTop = request_.keepBass = false;
  else if (count >= kMaxDraftSlots)
    request_.replace = true;
  request_.index = std::clamp(atEnd ? count : request_.index, 0, count - int(request_.replace));
  kept_ = std::min(kept_, count - 1);
  refresh(c);
}

void NextPanel::tick(Context& c) {
  sync(c);
  if (!token_) return;
  if (c.session.track(c.track).channel != channel_) capture(c, true);
  while (auto input = c.module.popInput()) {
    const auto& m = input->msg;
    if (input->token != token_ || m.channel() != channel_ || m.type() != 0x90 || !m.data2) continue;
    const int pad = padDegree(m.data1);
    if (!pad) continue;
    const int i = index_ / 7 * 7 + pad - 1;
    if (i < static_cast<int>(list_.choices.size())) {
      index_ = i;
      tone_ = 0;
    }
  }
}

void NextPanel::focus(Context& c, int index, bool sound) {
  const int count = static_cast<int>(list_.choices.size());
  if (!count) {
    c.flash = error_;
    return;
  }
  int oldPage = index_ / 7;
  index_ = wrap(index, count);
  tone_ = 0;
  if (oldPage != index_ / 7) refreshPads(c);
  if (sound)
    listen(c, Listen::Change);
  else
    c.session.stopSongPreview();
}

void NextPanel::position(Context& c, int index, bool replace) {
  int count = static_cast<int>(list_.source.size());
  if (!count) {
    c.flash = "Keep a first chord with Enter";
    return;
  }
  if (!replace && count >= kMaxDraftSlots) {
    c.flash = "Draft full · choose a slot to replace";
    return;
  }
  request_.index = std::clamp(index, 0, count - int(replace));
  request_.replace = replace;
  refresh(c);
}

void NextPanel::keep(Context& c) {
  if (list_.choices.empty()) {
    c.flash = error_;
    return;
  }
  auto song = *version_;
  auto& h = song.harmony;
  const auto& option = list_.choices[index_];
  const auto name = option.result.voice.name;
  placeChoice(h, request_, option);
  int count = static_cast<int>(h.draft.size());
  c.session.stopSongPreview();
  if (!change(c, std::move(song), "Next chord · " + name)) return;
  kept_ = request_.index;
  ++request_.index;
  if (request_.index >= count) request_.replace = false;
  if (count >= kMaxDraftSlots) {
    request_.replace = true;
    request_.index = std::min(request_.index, count - 1);
  }
  refresh(c);
  c.flash = "Kept " + name + " in slot " + std::to_string(kept_ + 1) + " · Ctrl+Z undoes · Esc returns";
}

void NextPanel::listen(Context& c, Listen part) {
  if (c.session.take() || c.session.followsClock()) {
    c.flash = "Finish recording and turn off F10 before previewing";
    return;
  }
  try {
    auto song = *version_;
    auto& h = song.harmony;
    bool original = part == Listen::Original;
    if (original && h.draft.empty()) {
      c.flash = "Keep one chord first";
      return;
    }
    if (!original) {
      if (list_.choices.empty()) {
        c.flash = error_;
        return;
      }
      placeChoice(h, request_, list_.choices[index_]);
    }
    // Preserve the register of every chord before slicing the transition.
    // Smoothing can depend on a chord outside the excerpt.
    auto keys = soundingKeys(h);
    h = withRegisters(h, keys, true);
    auto all = std::move(h.draft);
    h.draft.clear();
    int count = static_cast<int>(all.size()), row = 0;
    const int center = request_.index;
    playing_.clear();
    int first = -1, voices = 0;
    auto add = [&](int i) {
      if (first < 0) first = i;
      playing_.push_back({row, i});
      h.draft.push_back(all[i]);
      row += all[i].rows;
      voices = std::max(voices, playPolyphony(all[i], static_cast<int>(keys[i].size())));
    };
    bool wrapAround = false;
    if (part == Listen::Change) {
      if (center > 0)
        add(center - 1);
      else if (count > 1 && request_.loop) {
        add(count - 1);
        wrapAround = true;
      }
      add(center);
      if (center + 1 < count)
        add(center + 1);
      else if (count > 1 && request_.loop) {
        add(0);
        wrapAround = true;
      }
    } else if (part == Listen::Tone) {
      const int pitch = keys[center].at(tone_);
      auto tone = captureChord(h, std::span<const int>(&pitch, 1));
      tone.velocity = all[center].velocity;
      tone.rows = std::min(song.rowsPerBeat, all[center].rows);
      h.draft.push_back(tone);
      first = center;
      voices = 1;
    } else if (part == Listen::Single)
      add(center);
    else
      for (int i = 0; i < count; ++i) add(i);
    int at = c.cursor.global(c.session);
    for (int i = 0; i < first; ++i) at += all[i].rows;
    bool useBacking = backing_ && part != Listen::Tone && !wrapAround && at < version_->totalRows();
    auto temp = previewDraft(song, c.cursor.order, c.track);
    ensureChordInstrument(c);
    start_ = useBacking ? at : 0;
    mode_ = part;
    LoopMode loop = part == Listen::Draft || original ? LoopMode::Song : LoopMode::Once;
    c.session.previewSong(temp, {start_, loop}, useBacking ? c.track : -1);
    if (backing_ && part != Listen::Tone && !useBacking)
      c.flash = wrapAround ? "Hearing the return alone · o loops the full draft with backing"
                           : "Beyond song · hearing only the instrument";
    if (auto message = polyphony(c.session, c.track).warning(voices); !message.empty()) c.flash = message;
    if (!voices) c.flash = "Silent play grid · G in Chords edits the rhythm";
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
}

NextPanel::Action NextPanel::handle(Context& c, const Event& e) {
  sync(c);
  auto is = [&](char k) { return e == key(k); };
  if (e == Event::Escape || is('w')) return Action::Close;
  if (is('?') || is('p') || e == Event::CtrlZ || e == Event::CtrlY || e == Event::CtrlS) return Action::Pass;
  const int count = static_cast<int>(list_.choices.size());
  const int slots = static_cast<int>(list_.source.size());
  try {
    for (int pad = 0; pad < 7; ++pad) {
      if (!is(static_cast<char>('1' + pad))) continue;
      int i = index_ / 7 * 7 + pad;
      if (i < count)
        focus(c, i, true);
      else
        c.flash = count ? "Last page · [ previous choices" : error_;
      return Action::Stay;
    }
    if (e == Event::Return)
      keep(c);
    else if (e == Event::ArrowUp || e == Event::ArrowDown)
      focus(c, index_ + (e == Event::ArrowUp ? -1 : 1), true);
    else if (is('[') || is(']') || e == Event::PageUp || e == Event::PageDown) {
      int pages = (count + 6) / 7;
      if (pages) focus(c, 7 * wrap(index_ / 7 + (is('[') || e == Event::PageUp ? -1 : 1), pages), false);
    } else if (e == Event::Home || e == Event::End)
      focus(c, e == Event::Home ? 0 : count - 1, false);
    else if (is(' '))
      listen(c, Listen::Change);
    else if (is('n') || is(',') || is('.')) {
      if (count) {
        int n = static_cast<int>(list_.choices[index_].result.voice.pitches.size());
        tone_ = wrap(tone_ + (is(',') ? -1 : is('.') ? 1 : 0), n);
        listen(c, Listen::Tone);
      }
    } else if (is('z'))
      listen(c, Listen::Single);
    else if (is('o'))
      listen(c, Listen::Draft);
    else if (is('O'))
      listen(c, Listen::Original);
    else if (is('b')) {
      backing_ = !backing_;
      c.session.stopSongPreview();
    } else if (e == Event::F9)
      capture(c, !token_);
    else if (e == Event::F4) {
      if (count) {
        ensureChordInstrument(c);
        int n = need(list_.choices[index_], token_ != 0);
        auto detail = polyphony(c.session, c.track);
        if (fitVoices(c.session, c.track, n))
          c.flash = "Set " + std::to_string(n) + " voices · Ctrl+Z undoes";
        else if (!detail.current)
          c.flash = "Check voice settings on the instrument";
        else if (auto warning = detail.warning(n); !warning.empty())
          c.flash = warning;
        else
          c.flash = "Enough voices for this chord";
      }
    } else if (is('a'))
      position(c, slots, false);
    else if (e == Event::Tab || e == Event::TabReverse) {
      if (request_.replace)
        position(c, request_.index, false);
      else
        position(c, request_.index, true);
    } else if (is('<') || is('>')) {
      int index = request_.index + (is('>') ? 1 : -1);
      position(c, index, request_.replace);
    } else if (is('e')) {
      if (count) return Action::Load;
      c.flash = error_;
    } else {
      if (e == Event::ArrowLeft || e == Event::ArrowRight)
        request_.direction =
            static_cast<Direction>(wrap(static_cast<int>(request_.direction) + (e == Event::ArrowRight ? 1 : -1),
                                        static_cast<int>(Direction::Count)));
      else if (is('t') || is('T'))
        request_.color = static_cast<ChordColor>(
            wrap(static_cast<int>(request_.color) + (is('t') ? 1 : -1), static_cast<int>(ChordColor::Count)));
      else if (is('k'))
        request_.borrow = !request_.borrow;
      else if (is('l'))
        request_.loop = !request_.loop;
      else if (is('u') || is('d')) {
        if (!slots) {
          c.flash = "Keep a chord first";
          return Action::Stay;
        }
        auto& pin = is('u') ? request_.keepTop : request_.keepBass;
        pin = !pin;
      } else if (is('0')) {
        request_.color = ChordColor::Any;
        request_.direction = Direction::Mix;
        request_.borrow = request_.keepTop = request_.keepBass = request_.loop = false;
      } else {
        c.flash = "1–7 hear a change · Enter keeps it · Esc returns to Chords";
        return Action::Stay;
      }
      refresh(c);
    }
  } catch (const std::exception& ex) {
    c.flash = ex.what();
  }
  return Action::Stay;
}

Hints NextPanel::hints() const {
  return {{"1–7", "Hear"},
          {"⏎", "Keep"},
          {"←→", "Feel"},
          {"t", "Color"},
          {"F9", "MIDI"},
          {"Esc", "Done"},
          {"↑↓", "Try another choice"},
          {"[ ]", "More choices"},
          {"Spc", "Hear with neighbors"},
          {"z", "Hear this chord alone"},
          {", .", "Hear one voice at a time"},
          {"n", "Hear highlighted note"},
          {"o", "Loop draft including the choice"},
          {"O", "Loop only kept chords"},
          {"b", "Solo or hear with backing"},
          {"l", "Consider return to the first slot"},
          {"k", "Allow notes outside the key"},
          {"u", "Keep the top key"},
          {"d", "Keep the bass pitch class"},
          {"0", "Reset filters"},
          {"T", "Previous color"},
          {"Tab", "Switch replace / insert"},
          {"< >", "Change target position"},
          {"a", "Append at end"},
          {"e", "Take choice to shape controls"},
          {"F4", "Fit voices to selection"},
          {"F8", "Stop"},
          {"^Z ^Y", "Undo or redo draft edits"},
          {"^S", "Save project"}};
}

Element NextPanel::draft(Context& c, int width, int height) {
  const int count = static_cast<int>(list_.source.size());
  bool offer = !list_.choices.empty();
  const int here = request_.index;
  const auto& tr = c.module.transport();
  bool playing = tr.playing.load() && tr.preview.load();
  const bool original = playing && mode_ == Listen::Original;
  if (displayed_ != index_) {
    if (offer) {
      auto h = version_->harmony;
      placeChoice(h, request_, list_.choices.at(index_));
      prospect_ = voiceDraft(h);
    } else
      prospect_ = list_.source;
    displayed_ = index_;
  }
  const auto& voices = original ? list_.source : prospect_;
  int total = static_cast<int>(voices.size());
  int live = -1;
  if (playing) {
    int row = tr.global.load() - start_;
    for (auto [at, slot] : playing_)
      if (row >= at) live = slot;
  }
  int lines = std::max(1, height - 4);
  int first = std::clamp((live >= 0 ? live : here) - lines / 2, 0, std::max(0, total - lines));
  Elements list;
  for (int i = first; i < std::min(total, first + lines); ++i) {
    bool next = !original && i == here && offer;
    int source = i - (!original && offer && !request_.replace && i > here ? 1 : 0);
    int length = next ? choice().rows : version_->harmony.draft.at(source).rows;
    Color ink = live == i ? palette::green : next ? palette::accent : palette::text;
    auto name = voices[i].name;
    auto line = hbox({text(live == i ? "▶ "
                           : next    ? "› "
                                     : "  ") |
                          color(ink),
                      text(next ? "TRY " : padded(source + 1, 3) + " ") | color(next ? palette::accent : palette::dim),
                      text(fit(name, std::max(3, width - 12))) | color(ink) | bold, filler(),
                      text(std::to_string(length) + "r ") | color(palette::dim)});
    if (next) line = line | bgcolor(palette::raised);
    if (next)
      line = c.button(line, key(' '));
    else
      line = c.item(line, [this, source](Context& ctx) { position(ctx, source, true); }, {}, std::nullopt);
    list.push_back(line);
  }
  list.push_back(filler());
  if (request_.replace && here < count)
    list.push_back(text(" Was " + fit(list_.source[here].name, width - 6)) | color(palette::dim));
  else
    list.push_back(text(" " + std::to_string(count) + " kept") | color(palette::dim));
  auto action = request_.replace ? "Replace" : request_.index == count ? "Append" : "Insert";
  auto toggle = hbox({c.button(badge(std::string("Tab ") + action, palette::accent, false), Event::Tab), filler(),
                      c.button(badge("<", palette::value, false), key('<')),
                      c.button(badge(">", palette::value, false), key('>'))});
  list.push_back(toggle);
  list.push_back(hbox({c.button(badge("u Top", palette::lilac, request_.keepTop), key('u')),
                       c.button(badge("d Bass", palette::lilac, request_.keepBass), key('d')), filler(),
                       c.button(badge("l Loop", palette::value, request_.loop), key('l'))}));
  list.push_back(c.button(badge("a Add at end", palette::dim, false), key('a')));
  return vbox(std::move(list));
}

Element NextPanel::render(Context& c) {
  sync(c);
  const auto& h = version_->harmony;
  int count = static_cast<int>(list_.choices.size());
  bool wide = c.width >= 102;
  bool narrow = c.width < 76;
  int side = std::clamp(c.width / 3, 24, 46);
  int width = std::max(25, c.width - side - 2);
  int height = std::max(6, c.height - 9);
  const auto& tr = c.module.transport();
  bool running = tr.playing.load() && tr.preview.load();
  auto button = [&](char k, std::string s, Color ink, bool active = false) {
    return c.button(badge(s, ink, active), key(k));
  };
  auto header =
      hbox({badge("NEXT CHORD", palette::accent),
            text("  " + pitchClass(h.key) + " " + std::string(scaleFor(h.scale).label)) | bold,
            wide ? text(" · " + fit(trackLabel(c, c.track), 18)) | color(palette::dim) : text(""), filler(),
            button('k', request_.borrow ? "k Outside" : "k In key", request_.borrow ? palette::acid : palette::value),
            button('t', "t " + colorName(request_.color), palette::lilac),
            c.button(badge("F9 MIDI", palette::green, token_ != 0), Event::F9)});
  Elements directions{c.button(badge("←", palette::value, false), Event::ArrowLeft)};
  for (int i = 0; i < static_cast<int>(Direction::Count); ++i) {
    auto direction = static_cast<Direction>(i);
    std::string label(directionName(direction));
    if (c.width < 60 && label.size() > 6) label = direction == Direction::Tension ? "Tense" : "Rare";
    if (!narrow) directions.push_back(filler());
    directions.push_back(c.item(
        badge(label, palette::accent, direction == request_.direction),
        [this, direction](Context& ctx) {
          request_.direction = direction;
          refresh(ctx);
        },
        {}, std::nullopt));
  }
  if (!narrow) directions.push_back(filler());
  directions.push_back(c.button(badge("→", palette::value, false), Event::ArrowRight));
  int page = index_ / 7;
  Elements rows;
  if (!count) {
    rows.push_back(filler());
    rows.push_back(paragraph(error_) | color(palette::acid));
    rows.push_back(button('0', "0 Reset choices", palette::accent));
  }
  for (int hit = 0; hit < 7 && page * 7 + hit < count; ++hit) {
    int i = page * 7 + hit;
    const auto& option = list_.choices[i];
    const auto& v = option.result.voice;
    bool focus = i == index_;
    auto ink = focus ? palette::accent : palette::text;
    int name = std::clamp(width / 3, 11, 20);
    int extra = wide ? 16 : 0;
    auto reason = option.why;
    if (width < 44) reason = v.feel;
    auto line =
        hbox({badge(std::to_string(hit + 1), focus ? palette::accent : palette::dim, focus),
              text(" " + fit(v.name, name - 1)) | bold | color(ink) | size(WIDTH, EQUAL, name),
              wide ? text(fit(std::string(directionName(option.direction)), 10)) | size(WIDTH, EQUAL, 10) |
                         color(palette::value)
                   : text(""),
              text(fit(reason, std::max(4, width - name - 5 - extra))) | color(focus ? palette::lilac : palette::dim),
              filler(), wide ? text(std::to_string(option.need) + " v ") | color(palette::value) : text("")});
    if (focus) line = line | bgcolor(palette::raised);
    rows.push_back(c.button(line, key(static_cast<char>('1' + hit))));
  }
  rows.push_back(filler());
  if (count) {
    auto pageInfo = std::to_string(page + 1) + " / " + std::to_string((count + 6) / 7);
    rows.push_back(
        hbox({button('[', narrow ? "[" : "[ Back", palette::value), filler(), text(pageInfo) | color(palette::dim),
              filler(), button(']', narrow ? "]" : "] More", palette::value)}));
    const auto& option = list_.choices[index_];
    const auto& v = option.result.voice;
    rows.push_back(hbox({badge(fit(v.name, width / 2), palette::accent),
                         text("  " + fit(v.feel, width / 2 - 5)) | color(palette::lilac)}));
    std::span<const int> previous;
    if (list_.left >= 0) previous = list_.source[list_.left].pitches;
    Elements notes;
    for (int i = 0; i < static_cast<int>(v.pitches.size()); ++i) {
      auto name = noteName(v.pitches[i]);
      bool same = std::binary_search(previous.begin(), previous.end(), v.pitches[i]);
      auto label = badge(name, same ? palette::lilac : palette::value, i == tone_);
      if (i == tone_) label = label | ftxui::focus;
      notes.push_back(c.button(label, key('n'), [this, i](Context&) { tone_ = i; }));
    }
    rows.push_back(hbox(std::move(notes)) | xframe);
    if (height >= 19) {
      rows.push_back(pitchView(v.pitches, previous, std::min(160, width - 2)));
      if (height >= 21 && !previous.empty()) {
        auto moves = movement(previous, v.pitches);
        std::string route;
        for (const auto& link : moves.links) {
          if (!route.empty()) route += "   ";
          if (link.from < 0)
            route += "+" + noteName(v.pitches[link.to]);
          else if (link.to < 0)
            route += "−" + noteName(previous[link.from]);
          else if (previous[link.from] == v.pitches[link.to])
            route += noteName(previous[link.from]) + " =";
          else
            route += noteName(previous[link.from]) + "→" + noteName(v.pitches[link.to]);
        }
        rows.push_back(text(" " + fit(route, width - 2)) | color(palette::dim));
      }
    }
    if (height >= 13) {
      std::string summary = list_.left < 0 ? "Starts here" : std::to_string(option.shared) + " shared tones";
      summary += " · " + std::to_string(option.need) + " voices";
      if (option.result.outside) summary += " · " + std::to_string(option.result.outside) + " outside";
      rows.push_back(text(" " + fit(summary, width - 2)) | color(palette::dim));
    }
    if (height >= 14)
      rows.push_back(hbox({button('z', "z Alone", palette::value), button('e', "e Edit shape", palette::lilac),
                           narrow ? text("") : button('n', "n One note", palette::dim)}));
  }
  auto choices = pane(token_ ? "White keys C–B" : "1–7 · hear a change", vbox(std::move(rows)), palette::value) | flex;
  auto slots = pane(running && mode_ == Listen::Original ? "Original draft"
                                                         : "Draft · slot " + std::to_string(request_.index + 1),
                    draft(c, side - 2, height), palette::lilac) |
               size(WIDTH, EQUAL, side);
  std::string tip;
  if (count) {
    const auto& option = list_.choices[index_];
    tip = polyphony(c.session, c.track).warning(need(option, token_ != 0));
  }
  bool warning = !tip.empty();
  if (!warning)
    tip = token_   ? "C–B play the seven shapes · Enter keeps your choice"
          : narrow ? "Enter keeps · Esc returns to Chords"
                   : "Enter keeps one chord and offers the next · Esc returns with kept chords";
  auto status =
      hbox({button(' ', "Space Hear", palette::green, running && mode_ == Listen::Change),
            button('o', narrow ? "o Try" : "o With choice", palette::value, running && mode_ == Listen::Draft),
            button('O', narrow ? "O Kept" : "O Kept only", palette::lilac, running && mode_ == Listen::Original),
            filler(), button('b', backing_ ? "b +Song" : "b Solo", palette::dim),
            c.button(badge("↵ Keep", palette::green, false), Event::Return)});
  return vbox({header, hbox(std::move(directions)), hbox({choices, slots}) | flex,
               text(" " + fit(tip, c.width - 2)) | color(warning ? palette::record : palette::dim), status});
}
}  // namespace ion::ui
