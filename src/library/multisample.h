#pragma once

// An instrument sampled note by note: files that differ only in the note at
// the end of their names, like filterpad_C1.wav, filterpad_E1.wav…

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "project/paths.h"

namespace ion {

struct SampleNote {
  std::string name;  // what comes before the note
  int pitch = 0;     // as named, C3 = 60
  int take = 0;      // the number after it, for files recorded more than once
};
std::optional<SampleNote> noteInName(const std::string& stem);

struct Multisample {
  std::string name;
  struct Zone {
    std::filesystem::path file;
    int root = 60;  // the note that sounds at the file's own speed
  };
  std::vector<Zone> zones;  // up to 16, low to high
};
// The instrument a file belongs to, or a folder's largest one. Names disagree
// on which C is C3, and a bass patch may sound an octave or two under its key,
// so the files' own pitch decides the octave: playing C2 sounds C2.
// Empty when there are fewer than three notes.
Multisample findMultisample(const Paths& paths, const std::filesystem::path& fileOrFolder);


// Every such instrument in the sample index.
struct MultisampleEntry {
  std::string name;  // of its folder, or of the files where a folder has several
  std::filesystem::path file;  // one of its notes, for findMultisample
  int notes = 0, low = 0, high = 0;  // as named
  double seconds = 0;  // the longest
  float bright = 0;    // the centre of its spectrum in Hz
};
std::vector<MultisampleEntry> listMultisamples(const Paths& paths, std::span<const std::filesystem::path> roots = {});

}  // namespace ion
