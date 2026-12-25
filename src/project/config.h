#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "engine/module.h"

namespace ion {

// ~/.config/ion/config.toml: machine settings that aren't part of a project.
struct Config {
  // [audio]
  unsigned latencyFrames = 128;
  int audioThreads = 0;  // processors that render tracks; 0 decides by itself
  BeatOptions guide;
  std::string clickFile;
  // [midi]
  std::string midiInput = "OXI";  // connect inputs whose name contains this
  bool midiAcceptAll = false;     // …or every hardware input
  MidiTiming timing = MidiTiming::Tight;
  // [keyboard] — computer keyboard as piano (HANDOFF §8)
  int gateMs = 300;
  bool letterNotes = true;  // letters play notes where there is something to play (Alt+letter is the shortcut)
  std::string lowerRow = "zsxdcvgbhnjm,l.;/";  // C … E, base octave
  std::string upperRow = "q2w3er5t6y7ui9o0p";  // C … E, one octave up
  // [fm]
  bool programChange = true;   // program change on a track's channel picks from the project's program list
  bool previewOnMove = false;  // play a short C3 each time the browser loads a patch
  std::string importFolder;    // the last folder imported, offered next time
  // [samples]
  std::vector<std::string> sampleRoots = {"~/ion/samples"};  // where the sample browser starts; "~/" allowed
  bool samplePreview = true;   // moving onto a file in the sample browser plays it
  int previewLevelDb = -6;     // the preview's level into the master
  // [project]
  int autosaveMinutes = 2;
  int previousSaves = 20;  // rolling project JSON history, 0 disables it
  bool openLastProject = true;

  // Missing file → defaults. Unknown or bad values are reported in `warnings`
  // and fall back to defaults; never throws.
  static Config load(const std::filesystem::path& path, std::vector<std::string>& warnings);
  bool save(const std::filesystem::path& path, std::string& error) const;
};

}  // namespace ion
