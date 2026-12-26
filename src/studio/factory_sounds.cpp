#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>

#include "engine/fm/dx7_voice.h"
#include "studio/sounds.h"

namespace ion {
namespace {
using Controls = std::initializer_list<std::pair<const char*, float>>;
struct Envelope {
  float attack, decay, sustain, release;
};
struct Pair {
  uint8_t carrier, level, modulator, depth, decay, sustain;
  uint8_t fine = 0, detune = 7, response = 3;
};

// Three independent pairs of operators, with velocity shaping the
// brightness. Build each patch from the init voice with no external bank.
syx::Voice sixOp(std::string_view label, const std::array<Pair, 3>& pairs, uint8_t feedback) {
  auto voice = syx::initVoice();
  voice[dx7::kAlgorithmByte] = 4;
  voice[dx7::kFeedbackByte] = feedback;
  std::fill(voice.begin() + syx::kNameOffset, voice.end(), static_cast<uint8_t>(' '));
  std::copy_n(label.begin(), std::min<std::size_t>(label.size(), syx::kNameLength), voice.begin() + syx::kNameOffset);
  for (int i = 0; i < 3; ++i) {
    auto pair = pairs[i];
    auto* carrier = voice.data() + dx7::opOffset(2 * i + 1);
    auto* mod = voice.data() + dx7::opOffset(2 * i + 2);
    carrier[16] = pair.level;
    carrier[18] = pair.carrier;
    carrier[20] = pair.detune;
    carrier[3] = 43;
    carrier[15] = 1;
    mod[0] = 97;
    mod[1] = pair.decay;
    mod[2] = 43;
    mod[3] = 49;
    mod[4] = 99;
    mod[5] = mod[6] = pair.sustain;
    mod[12] = 2;
    mod[13] = 2;
    mod[15] = pair.response;
    mod[16] = pair.depth;
    mod[18] = pair.modulator;
    mod[19] = pair.fine;
    mod[20] = pair.detune;
  }
  return voice;
}

std::vector<SynthSound> bank() {
  std::vector<SynthSound> list;
  std::string family;
  auto add = [&](EngineType engine, const char* id, const char* name, const char* feel, Envelope e,
                 Controls controls) -> SynthSound& {
    auto& s = list.emplace_back(makeSound(engine, id, name, family, feel));
    s.set("amp.attack", e.attack);
    s.set("amp.hold", 1);
    s.set("amp.decay", e.decay);
    s.set("amp.sustain", e.sustain);
    s.set("amp.release", e.release);
    s.set("vel.amp", .45f);
    if (engine != EngineType::Acid) s.set("poly", engine == EngineType::Fm ? 16 : 8);
    for (const auto& [key, value] : controls) s.set(key, value);
    return s;
  };
  auto plaits = [&](const char* id, const char* name, const char* feel, int model, float h, float t, float m,
                    Envelope e, Controls controls = {}) {
    auto& s = add(EngineType::Plaits, id, name, feel, e, controls);
    s.set("model", static_cast<float>(model));
    s.set("harmonics", h);
    s.set("timbre", t);
    s.set("morph", m);
  };
  auto fm = [&](const char* id, const char* name, const char* feel, Envelope e, Pair a, Pair b, Pair c,
                uint8_t feedback, Controls controls = {}) {
    auto& s = add(EngineType::Fm, id, name, feel, e, controls);
    s.voice = sixOp(name, {a, b, c}, feedback);
  };
  auto acid = [&](const char* id, const char* name, const char* feel, float wave, float cutoff, float res, float env,
                  float decay, float slide, Envelope e, Controls controls = {}) {
    auto& s = add(EngineType::Acid, id, name, feel, e, controls);
    s.set("waveform", wave);
    s.set("cutoff", cutoff);
    s.set("resonance", res);
    s.set("envmod", env);
    s.set("decay", decay);
    s.set("slide", slide);
  };
  auto chip = [&](const char* id, const char* name, const char* feel, int shape, int bits, float cutoff, Envelope e,
                  Controls controls = {}) {
    auto& s = add(EngineType::Chip, id, name, feel, e, controls);
    s.set("shape", static_cast<float>(shape));
    s.set("bits", static_cast<float>(bits));
    s.set("cutoff", cutoff);
    s.set("filter", 1);
  };

  family = "Keys";
  fm("felt_tines", "Felt Tines", "Soft keys with a bright edge on harder hits", {3, 1300, .33f, 270},
     {1, 92, 1, 68, 49, 57}, {1, 80, 14, 61, 68, 0, 2, 8, 6}, {2, 73, 2, 52, 55, 61, 0, 6}, 1);
  fm("reed_room", "Reed Room", "Hollow electric keys with a short bark", {2, 850, .48f, 205}, {1, 90, 2, 71, 57, 81},
     {1, 82, 4, 65, 61, 28, 0, 9, 4}, {3, 69, 1, 54, 57, 55, 0, 5}, 3);
  fm("pure_bars", "Pure Bars", "Sine drawbars and a light upper click", {4, 255, .82f, 72}, {1, 91, 1, 40, 67, 40},
     {2, 83, 2, 34, 55, 30}, {3, 76, 6, 64, 75, 0}, 0, {{"vel.amp", .18f}});
  plaits("night_glass", "Night Glass", "Glass keys, close harmonics and a rounded attack", 4, .51f, .25f, .43f,
         {9, 840, .41f, 420}, {{"lpg.colour", .39f}, {"lpg.decay", .61f}, {"env.timbre", .19f}});
  plaits("saw_felt", "Saw Felt", "Warm filtered waves with a soft opening", 16, .17f, .43f, .24f, {14, 760, .59f, 310},
         {{"env.timbre", .24f}, {"lpg.decay", .58f}});
  chip("paper_pulse", "Paper Pulse", "Muted pulse keys through a dark low pass", 1, 7, 1580, {6, 500, .27f, 220},
       {{"size", 64}, {"resonance", .13f}, {"level", -2}});

  family = "Pads";
  fm("quiet_choir", "Quiet Choir", "Three closely tuned voices with a soft slow swell", {270, 1900, .84f, 1240},
     {1, 88, 1, 65, 30, 79, 0, 4}, {1, 85, 3, 60, 37, 75, 0, 10}, {2, 72, 1, 54, 54, 79}, 2);
  fm("air_organ", "Air Organ", "A light, open upper register for large chords", {107, 1600, .77f, 960},
     {1, 89, 2, 46, 50, 59, 0, 5}, {2, 78, 1, 56, 52, 82, 1, 8}, {4, 69, 5, 49, 52, 78, 0, 9}, 1);
  plaits("amber_halo", "Amber Halo", "Soft analog pad with a slow release", 0, .51f, .23f, .82f,
         {320, 1600, .74f, 1480}, {{"lpg.mode", 2}, {"out.aux", .18f}, {"vel.amp", .4f}});
  plaits("drift_ice", "Drift Ice", "Airy wavetable wash with a glassy edge", 5, .62f, .14f, .36f,
         {410, 1200, .72f, 1720}, {{"lpg.mode", 2}, {"out.aux", .28f}});
  plaits("cloud_fold", "Cloud Fold", "Wide soft saw swarm for sustained chords", 8, .18f, .47f, .84f,
         {168, 1500, .65f, 1330}, {{"lpg.mode", 2}, {"vel.amp", .6f}});
  plaits("soft_reed", "Soft Reed", "A breathy pad with a narrow formant", 3, .28f, .36f, .29f, {195, 1720, .67f, 920},
         {{"lpg.decay", .83f}, {"lpg.colour", .29f}, {"env.morph", .08f}});

  family = "Bass";
  acid("rubber", "Rubber", "Rounded square bass, accented when played hard", .94f, 490, .48f, .61f, 403, 75,
       {.5f, 520, .66f, 148}, {{"accent", .7f}, {"level", -3}});
  acid("sub_slide", "Sub Slide", "Low resonant saw with a smooth long slide", .12f, 320, .19f, .26f, 370, 149,
       {3, 710, .82f, 120}, {{"accent", .23f}, {"tune", -12}});
  acid("acid_tip", "Acid Tip", "Narrow percussive sweep and a sharp accent", .33f, 622, .77f, .77f, 251, 39,
       {.2f, 370, .27f, 94}, {{"accent", .83f}, {"level", -5}});
  fm("knuckle", "Knuckle", "Sharp finger attack over a clean low fundamental", {1, 460, .48f, 115},
     {1, 95, 1, 76, 63, 62}, {1, 77, 3, 72, 71, 34}, {2, 74, 5, 74, 81, 0}, 3, {{"mono", 1}, {"poly", 1}});
  plaits("round_bass", "Round Bass", "Soft folded triangle with a warm low end", 1, .14f, .24f, .41f,
         {1, 410, .6f, 142}, {{"poly", 1}, {"lpg.colour", .28f}, {"env.timbre", .21f}, {"glide", 49}});
  chip("sub_pulse", "Sub Pulse", "Low pulse with a short, solid tail", 2, 7, 680, {3, 355, .68f, 108},
       {{"poly", 1}, {"level", -3}, {"glide", 35}, {"resonance", .09f}});

  family = "Leads";
  acid("filament", "Filament", "Thin bright saw for overlapping glides", 0, 2070, .46f, .39f, 824, 123,
       {4, 750, .71f, 270}, {{"accent", .38f}, {"level", -5}});
  acid("wire", "Wire", "Cutting resonant square with a quick snap", 1, 1220, .81f, .58f, 318, 22, {.5f, 360, .35f, 135},
       {{"accent", .43f}, {"level", -6}});
  plaits("phase_ribbon", "Phase Ribbon", "Singing phase distortion with portamento", 17, .29f, .4f, .63f,
         {12, 840, .7f, 340}, {{"glide", 78}, {"poly", 1}, {"env.timbre", .15f}});
  plaits("vowel", "Vowel", "Vocal lead with a rounded formant", 3, .39f, .58f, .26f, {21, 565, .75f, 290},
         {{"poly", 2}, {"glide", 31}, {"env.morph", .26f}});
  chip("penny_pipe", "Penny Pipe", "Bright narrow pulse with a fast response", 0, 6, 4500, {2, 330, .6f, 169},
       {{"size", 128}, {"level", -3}, {"poly", 2}, {"glide", 26}});
  fm("brass_pin", "Brass Pin", "Reedy brass edge, sensitive to velocity", {17, 420, .73f, 220}, {1, 91, 1, 75, 50, 85},
     {1, 80, 2, 70, 57, 80, 0, 10}, {2, 77, 1, 62, 62, 66, 0, 5}, 4, {{"poly", 4}, {"vel.amp", .39f}});

  family = "Plucks";
  plaits("cedar", "Cedar", "Muted plucked string with a woody decay", 11, .18f, .35f, .52f, {.5f, 950, .12f, 430},
         {{"lpg.mode", 1}, {"lpg.decay", .66f}, {"vel.lpg", .78f}});
  plaits("bridge", "Bridge", "Bright string played close to the bridge", 11, .46f, .81f, .57f, {1, 1230, .13f, 410},
         {{"lpg.mode", 1}, {"lpg.decay", .68f}, {"out.aux", .14f}});
  plaits("short_fold", "Short Fold", "Tight pop with a small movement in tone", 1, .33f, .24f, .64f,
         {.8f, 184, .05f, 130}, {{"lpg.mode", 1}, {"lpg.decay", .31f}, {"env.timbre", .28f}});
  fm("thumb", "Thumb", "Soft nylon-like attack with low overtones", {2, 710, .11f, 253}, {1, 93, 1, 68, 58, 55},
     {1, 79, 2, 66, 63, 51, 0, 8}, {2, 70, 3, 63, 75, 27}, 1);
  fm("crystal_pick", "Crystal Pick", "Crisp, delicate attack over a hollow body", {1, 480, .1f, 390},
     {1, 91, 2, 74, 58, 32}, {2, 76, 5, 67, 70, 0, 0, 9}, {4, 64, 11, 66, 78, 0, 4, 5, 6}, 2);
  chip("pixel", "Pixel", "Short triangle with a grainy decay", 5, 5, 3850, {.5f, 221, .06f, 142},
       {{"size", 28}, {"mult", 2}, {"rate", 18500}, {"warp", .07f}, {"level", -2}});

  family = "Bells";
  plaits("porcelain", "Porcelain", "A clear ceramic strike with a fine ringing tail", 12, .38f, .64f, .72f,
         {.2f, 1600, .07f, 850}, {{"lpg.mode", 1}, {"lpg.decay", .76f}});
  plaits("dark_gong", "Dark Gong", "Lower metallic strike, slow decay", 12, .81f, .32f, .81f, {2, 2410, .1f, 1260},
         {{"lpg.mode", 1}, {"lpg.decay", .91f}, {"out.aux", .08f}});
  plaits("hour", "Hour", "Bright two-operator chime with soft feedback", 2, .61f, .49f, .38f, {3, 1410, .12f, 780},
         {{"env.timbre", .13f}, {"lpg.decay", .81f}});
  fm("silver", "Silver", "Fine inharmonic overtones and a long clean decay", {2, 2240, .04f, 1210},
     {1, 91, 3, 75, 43, 21, 45}, {2, 75, 7, 70, 49, 28, 9, 9}, {5, 63, 11, 68, 59, 0, 15, 5}, 1);
  fm("rosewood", "Rosewood", "Rounded mallet attack, mellow short ring", {1, 810, .04f, 370}, {1, 95, 2, 59, 59, 27},
     {3, 72, 1, 53, 68, 0}, {4, 65, 8, 68, 80, 0}, 0);
  chip("prism", "Prism", "Digital ping with a softened high end", 6, 6, 6900, {.5f, 900, .03f, 635},
       {{"size", 88}, {"warp", .26f}, {"limit", 1}, {"amp", 4}, {"level", -2}});

  family = "Drums";
  plaits("low_drum", "Low Drum", "Long low kick, try a low key", 13, .43f, .25f, .68f, {.2f, 740, .13f, 540},
         {{"lpg.mode", 1}, {"lpg.decay", .79f}, {"poly", 2}});
  plaits("punch_drum", "Punch Drum", "Short kick with an accented attack", 13, .72f, .66f, .35f, {.2f, 320, .07f, 263},
         {{"lpg.mode", 1}, {"lpg.decay", .56f}, {"poly", 2}});
  plaits("dry_snare", "Dry Snare", "Tight synthetic snare with a noisy edge", 14, .64f, .46f, .41f,
         {.2f, 312, .06f, 245}, {{"lpg.mode", 1}, {"lpg.decay", .44f}, {"poly", 3}});
  plaits("short_hat", "Short Hat", "Tight metallic tick with a short stop", 15, .19f, .74f, .23f, {.2f, 102, 0, 72},
         {{"lpg.mode", 1}, {"lpg.decay", .22f}, {"poly", 2}});
  plaits("loose_hat", "Loose Hat", "Loose, noisy cymbal with a long release", 15, .72f, .57f, .76f,
         {.2f, 910, .04f, 462}, {{"lpg.mode", 1}, {"lpg.decay", .81f}, {"poly", 3}});
  chip("sand", "Sand", "Dry, low-resolution noise percussion", 8, 3, 5300, {.3f, 128, 0, 110},
       {{"size", 128}, {"rate", 17400}, {"level", -4}, {"poly", 3}});

  family = "Textures";
  plaits("rain", "Rain", "Dusty particles through a resonant filter", 10, .56f, .72f, .42f, {178, 1090, .85f, 1020},
         {{"lpg.mode", 2}, {"out.aux", .08f}, {"poly", 4}});
  plaits("mist", "Mist", "Breathy filtered noise with a slow swell", 9, .41f, .6f, .68f, {415, 1370, .68f, 1320},
         {{"lpg.mode", 2}, {"poly", 4}});
  plaits("terrain", "Terrain", "A rough moving wavetable surface", 21, .63f, .24f, .73f, {37, 1700, .4f, 705},
         {{"env.morph", .14f}, {"env.timbre", .2f}, {"out.aux", .13f}});
  plaits("mouth", "Mouth", "Fading synthetic vowel with a changing tone", 7, .11f, .48f, .73f, {61, 1180, .23f, 440},
         {{"env.morph", -.28f}, {"lpg.decay", .64f}});
  chip("woven_wire", "Woven Wire", "Low-rate folded wave with noisy sidebands", 4, 4, 2900, {55, 1100, .4f, 690},
       {{"level", -4}, {"size", 23}, {"mirror", .63f}, {"warp", -.36f}, {"limit", 2}, {"amp", 7}, {"rate", 12100}});
  acid("high_water", "High Water", "Slow attack and a long resonant sweep", .48f, 760, .81f, .67f, 1850, 213,
       {134, 1290, .55f, 440}, {{"level", -5}, {"accent", .5f}});

  // The usual parts of house, techno, drum and bass, disco and hip-hop.
  family = "Bass";
  fm("deep_sub", "Deep Sub", "Nearly a sine, with just enough above it for small speakers", {2, 1400, .85f, 90},
     {1, 96, 1, 46, 40, 60}, {1, 62, 2, 48, 45, 40}, {2, 52, 1, 40, 45, 40}, 0, {{"mono", 1}, {"poly", 1}, {"vel.amp", .2f}});
  fm("long_eight", "Long Eight", "A long decaying low sine with a knock at the front", {.3f, 1500, 0, 160},
     {1, 97, 1, 66, 92, 20}, {1, 74, 1, 58, 80, 30}, {1, 56, 6, 74, 96, 0}, 0, {{"mono", 1}, {"poly", 1}, {"vel.amp", .2f}});
  fm("organ_bass", "Organ Bass", "Hollow and round, the bass of a hundred house records", {.8f, 330, .42f, 70},
     {1, 95, 1, 66, 66, 50}, {2, 88, 1, 72, 72, 30}, {3, 78, 1, 66, 76, 0}, 2, {{"mono", 1}, {"poly", 1}});
  plaits("reese", "Reese", "Two saws pulling against each other, for long low notes", 0, .56f, .5f, .97f,
         {4, 900, .92f, 120}, {{"poly", 1}, {"lpg.mode", 2}, {"glide", 40}, {"vel.amp", .2f}});
  plaits("low_current", "Low Current", "A filtered saw that opens on every note", 16, .3f, .52f, .6f, {1, 420, .55f, 110},
         {{"poly", 1}, {"lpg.mode", 2}, {"env.timbre", .3f}, {"glide", 25}});
  plaits("steel_low", "Steel Low", "Folded and hard, with a bite that follows the velocity", 1, .62f, .7f, .3f,
         {.5f, 260, .4f, 80}, {{"poly", 1}, {"lpg.mode", 1}, {"lpg.decay", .45f}, {"env.timbre", .35f}});

  family = "Keys";
  fm("block_piano", "Block Piano", "Bright and short on purpose, for piano house chords", {.4f, 1100, .12f, 190},
     {1, 93, 1, 90, 50, 66}, {1, 88, 3, 87, 56, 52, 0, 9}, {2, 82, 7, 82, 70, 30, 0, 5}, 5);
  fm("dusty_tines", "Dusty Tines", "Dark electric piano with a slow beat in it", {4, 1500, .3f, 330},
     {1, 93, 1, 57, 46, 50, 0, 4}, {1, 84, 1, 52, 48, 50, 0, 11}, {1, 60, 11, 50, 80, 0}, 0, {{"vel.amp", .6f}});
  fm("nickel_clav", "Nickel Clav", "Thin, quick and nasal, made to be played against the beat", {.2f, 420, .1f, 45},
     {1, 90, 3, 88, 55, 66}, {3, 82, 4, 82, 60, 50}, {5, 72, 3, 78, 66, 30}, 6);
  fm("house_organ", "House Organ", "Percussive drawbars, tight enough for off-beats", {.5f, 260, .55f, 60},
     {1, 92, 1, 62, 60, 60}, {3, 86, 1, 60, 60, 60}, {6, 80, 1, 72, 80, 0}, 2, {{"vel.amp", .2f}});

  family = "Pads";
  plaits("ensemble", "Ensemble", "String machine, wide and slow to arrive", 22, .35f, .55f, .6f, {240, 1500, .85f, 900},
         {{"lpg.mode", 2}, {"out.aux", .3f}, {"vel.amp", .3f}});
  plaits("low_sun", "Low Sun", "Warm filtered saws, closed most of the way", 16, .12f, .46f, .5f, {380, 1800, .8f, 1500},
         {{"lpg.mode", 2}, {"env.timbre", .12f}, {"vel.amp", .4f}});
  plaits("undertow", "Undertow", "Dark moving wavetable for long notes", 5, .3f, .2f, .15f, {620, 2200, .85f, 2100},
         {{"lpg.mode", 2}, {"env.morph", .22f}, {"out.aux", .15f}});
  fm("glass_choir", "Glass Choir", "High, thin voices with a glint behind them", {420, 1900, .8f, 1700},
     {2, 86, 2, 68, 34, 75, 0, 4}, {1, 84, 3, 72, 36, 75, 0, 10}, {4, 76, 7, 66, 45, 60, 0, 8}, 2);

  family = "Leads";
  plaits("wide_saw", "Wide Saw", "Many detuned saws, bright and loud", 8, .1f, .32f, .98f, {4, 700, .85f, 260},
         {{"lpg.mode", 2}, {"vel.amp", .3f}});
  plaits("soft_square", "Soft Square", "Round square with a slow slide", 0, .5f, .5f, .5f, {14, 800, .75f, 260},
         {{"poly", 1}, {"glide", 70}, {"lpg.colour", .1f}, {"lpg.decay", .8f}});
  plaits("vacuum", "Vacuum", "Restless, reedy and too big for the room", 8, .42f, .62f, .9f, {30, 900, .8f, 340},
         {{"lpg.mode", 2}, {"glide", 90}, {"poly", 2}, {"env.pitch", .06f}});
  fm("disco_brass", "Disco Brass", "Tight brass section for stabs and short falls", {22, 380, .7f, 130},
     {1, 90, 1, 94, 44, 88, 0, 5}, {1, 88, 1, 92, 46, 88, 0, 10}, {2, 82, 1, 84, 50, 80}, 7, {{"vel.amp", .5f}});

  family = "Plucks";
  plaits("dub_stab", "Dub Stab", "Short dark chord, made for a long delay", 16, .42f, .5f, .5f, {.5f, 170, .04f, 120},
         {{"lpg.mode", 1}, {"lpg.decay", .4f}, {"env.timbre", .32f}});
  plaits("saw_pluck", "Saw Pluck", "Bright saws that close as fast as they open", 8, .1f, .4f, .9f, {.5f, 230, .08f, 210},
         {{"lpg.mode", 1}, {"lpg.decay", .42f}, {"lpg.colour", .8f}});
  fm("rave_stab", "Rave Stab", "Hard hybrid chord hit with a metal edge", {.3f, 300, .15f, 90}, {1, 91, 1, 92, 50, 72},
     {2, 84, 3, 86, 55, 60, 0, 10}, {3, 76, 1, 85, 60, 55, 0, 4}, 7);
  fm("hollow_mallet", "Hollow Mallet", "Woody and quick, between a marimba and a bottle", {.3f, 340, 0, 180},
     {1, 95, 4, 58, 80, 0}, {4, 66, 1, 40, 70, 0}, {1, 74, 10, 46, 88, 0, 0, 9}, 0);

  family = "Textures";
  plaits("vinyl_dust", "Vinyl Dust", "Sparse crackle with nothing under it", 10, .95f, .8f, .42f, {20, 2000, .9f, 600},
         {{"lpg.mode", 2}, {"poly", 1}, {"out.aux", 1}, {"level", -6}});
  plaits("far_wind", "Far Wind", "Slow filtered air to put behind a breakdown", 9, .45f, .75f, .3f, {1500, 3000, .8f, 2800},
         {{"lpg.mode", 2}, {"poly", 2}, {"env.timbre", .2f}});

  // Patch-level trims in dB. Leave the user's fader, sends and inserts
  // intact. Keep extra headroom for sustained, many-voice patches.
  const std::pair<const char*, float> offsets[]{
      {"felt_tines", 9},    {"reed_room", 10},   {"pure_bars", 8},   {"night_glass", -6},  {"saw_felt", -2},
      {"paper_pulse", -4},  {"quiet_choir", 10}, {"air_organ", 11},  {"amber_halo", -9},   {"drift_ice", -1},
      {"cloud_fold", -7},   {"soft_reed", -1},   {"rubber", 10},     {"sub_slide", 4},     {"acid_tip", 11},
      {"knuckle", 12},      {"round_bass", -1},  {"sub_pulse", -3},  {"filament", 10},     {"wire", 14},
      {"phase_ribbon", -6}, {"vowel", 5},        {"penny_pipe", -3}, {"brass_pin", 10},    {"cedar", 10},
      {"bridge", 1},        {"short_fold", 1},   {"thumb", 10},      {"crystal_pick", 12}, {"pixel", -1},
      {"porcelain", -6},    {"dark_gong", -5},   {"hour", -4},       {"silver", 12},       {"rosewood", 12},
      {"prism", -3},        {"low_drum", 1},     {"punch_drum", -3}, {"dry_snare", 1},     {"short_hat", 3},
      {"loose_hat", 2},     {"sand", 2},         {"rain", 2},        {"mist", -8},         {"terrain", -2},
      {"mouth", 8},         {"woven_wire", 9},   {"high_water", 14},
      {"deep_sub", 11},     {"long_eight", 10},  {"organ_bass", 12}, {"reese", -1},        {"low_current", 1},
      {"block_piano", 11},  {"dusty_tines", 12}, {"nickel_clav", 12}, {"house_organ", 11}, {"ensemble", 2},
      {"low_sun", -3},      {"undertow", -1},    {"glass_choir", 12}, {"wide_saw", -7},    {"soft_square", -3},
      {"vacuum", -5},       {"disco_brass", 11}, {"dub_stab", 4},    {"saw_pluck", -5},    {"rave_stab", 12},
      {"hollow_mallet", 12}, {"vinyl_dust", -1},  {"far_wind", -2}};
  for (const auto& [name, offset] : offsets) {
    auto it = std::find_if(list.begin(), list.end(), [&](const auto& row) { return row.id == name; });
    if (it == list.end()) throw std::logic_error("Unknown factory trim");
    it->set("level", it->get("level") + offset);
  }
  std::set<std::string> ids;
  for (auto& sound : list) {
    if (!ids.emplace(sound.id).second) throw std::logic_error("Duplicate factory sound ID");
    sound.check();
  }
  return list;
}
}  // namespace
std::span<const SynthSound> factorySounds() {
  static const auto sounds = bank();
  return sounds;
}
}  // namespace ion
