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
std::string padded(int n, int digits = 2);
std::string decimal(double n, int precision = 2);
std::string trackLabel(Context& ctx, int track);
std::string auditionProblem(const Context& ctx, int track);
void ensureChordInstrument(Context& ctx);
ftxui::Element badge(const std::string& s, ftxui::Color c, bool filled = true);
ftxui::Element studioBar(Context& ctx, const std::string& title);
void isolateCursor(Context& ctx);
void playCursor(Context& ctx, LoopMode mode = LoopMode::Once);
bool studioSpace(Context& ctx);
}  // namespace ion::ui
