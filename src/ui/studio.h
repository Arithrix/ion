#pragma once
#include "project/session.h"
#include "studio/arrange.h"
#include "ui/screens.h"

namespace ion::ui {
const Pattern& pattern(Context& ctx);
Pattern& pattern(Context& ctx, Song& copy);
bool change(Context& ctx, Song song, const std::string& label);
bool arrange(Context& ctx, Song song, const std::string& label, SectionEdit edit = {});
void prompt(Context& ctx, std::string title, std::string value, std::function<void(Context&, const std::string&)> done,
            bool path = false);
void promptNumber(Context& ctx, const std::string& title, double value, double lo, double hi,
                  std::function<void(Context&, double)> done, bool integer = false);
// The track a digit picks: 1–8 among the eight the selected one (or `from`) is
// in, so 9–16 with track 12 selected. Nothing for other keys, or where there's no track.
std::optional<int> trackKey(const Context& ctx, const ftxui::Event& e, int from = -1);
// The first of `count` rows to draw when `visible` fit, with `at` in view.
int firstShown(int at, int count, int visible);
std::string padded(int n, int digits = 2);
std::string decimal(double n, int precision = 2);
// A MIDI channel as people count it, "—" for none.
std::string channelText(int channel);
// What a drum track plays at a pitch, in up to four letters ("kick", "ohat"), or "".
std::string drumLabel(const Context& ctx, int track, int pitch);
// An audio file's name without its extension or the tempo in front.
std::string audioLabel(const std::string& file);
std::string trackLabel(Context& ctx, int track);
// Adding, copying, removing and moving the selected track, with everything it holds.
enum class TrackEdit { Add, Duplicate, Remove, Up, Down };
void editTrack(Context& ctx, TrackEdit what);
std::string auditionProblem(const Context& ctx, int track);
void ensureChordInstrument(Context& ctx);
ftxui::Element badge(const std::string& s, ftxui::Color c, bool filled = true);
ftxui::Element studioBar(Context& ctx, const std::string& title);
void isolateCursor(Context& ctx);
void playCursor(Context& ctx, LoopMode mode = LoopMode::Once);
bool studioSpace(Context& ctx);
}  // namespace ion::ui
