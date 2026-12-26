cmake_minimum_required(VERSION 3.25)

# The one place the version lives (HANDOFF §15). scripts/release.sh edits
# these two lines. ION_PRERELEASE is empty or e.g. "-dev.4".
project(ion VERSION 2.0.0 LANGUAGES C CXX)
set(ION_PRERELEASE "-dev.1")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

option(ION_BUILD_TESTS "Build the test suite" ON)

# Rebuilds: reuse object files through ccache when it's installed.
find_program(ION_CCACHE ccache)
if(ION_CCACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
  set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env CCACHE_SLOPPINESS=pch_defines,time_macros,include_file_mtime,include_file_ctime ${ION_CCACHE})
  set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_C_COMPILER_LAUNCHER})
endif()

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)

# Optimisation (DECISIONS D-62), for every target, vendored code included:
# -O3, maths without errno or traps (nothing in ion reads either), and on
# x86-64 the AVX2/FMA generation of CPUs (2013 on; this laptop's i7-1270P has
# it). Measured with ion-bench: reverb ~45% faster, drums ~30%, the idle mixer
# ~35%, Plaits ~12%. ION_PORTABLE builds for any 64-bit x86 instead. ion
# checks the CPU at start-up rather than crashing on an older one.
option(ION_PORTABLE "x86-64: build for any 64-bit CPU, not just AVX2/FMA ones" OFF)
set(ION_OPT "-O3 -fno-math-errno -fno-trapping-math")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64" AND NOT ION_PORTABLE)
  string(APPEND ION_OPT " -march=x86-64-v3")
endif()
# Release: with debug info (split out by release.sh), and the C++ runtime
# linked statically so the binary runs on other distros (the Comet). The dev
# build (RelWithDebInfo) uses the same flags, so the tests test what ships.
option(ION_DEBUG_INFO "Release builds: include debug info (release.sh splits it out)" ON)
set(ION_G "-g")
if(NOT ION_DEBUG_INFO)
  set(ION_G "")
endif()
set(CMAKE_CXX_FLAGS_RELEASE "${ION_OPT} ${ION_G} -DNDEBUG")
set(CMAKE_C_FLAGS_RELEASE "${ION_OPT} ${ION_G} -DNDEBUG")
set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "${ION_OPT} -g -DNDEBUG")
set(CMAKE_C_FLAGS_RELWITHDEBINFO "${ION_OPT} -g -DNDEBUG")
add_link_options($<$<CONFIG:Release>:-static-libstdc++> $<$<CONFIG:Release>:-static-libgcc>)

add_subdirectory(third_party)
include(cmake/dexed.cmake)

# ---- version header, regenerated on every build ---------------------------
set(ION_GENERATED_DIR ${CMAKE_BINARY_DIR}/generated)
# The 48 kHz mono timing cue travels with the executable.
file(MAKE_DIRECTORY "${ION_GENERATED_DIR}")
set(ION_CLICK "${CMAKE_CURRENT_SOURCE_DIR}/assets/click.wav")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ION_CLICK}")
file(READ "${ION_CLICK}" ION_CLICK_BYTES OFFSET 44 HEX)
string(REGEX REPLACE "(..)" "0x\\1," ION_CLICK_BYTES "${ION_CLICK_BYTES}")
file(CONFIGURE OUTPUT "${ION_GENERATED_DIR}/click_pcm.inc" CONTENT "@ION_CLICK_BYTES@" @ONLY)
add_custom_target(ion_version_header
  COMMAND ${CMAKE_COMMAND}
          -DION_VERSION=${PROJECT_VERSION}${ION_PRERELEASE}
          -DION_SOURCE_DIR=${CMAKE_SOURCE_DIR}
          -DION_OUTPUT=${ION_GENERATED_DIR}/ion_version.h
          -P ${CMAKE_SOURCE_DIR}/cmake/version.cmake
  BYPRODUCTS ${ION_GENERATED_DIR}/ion_version.h
  COMMENT "Generating ion_version.h")

# ---- warnings for our own code only ---------------------------------------
add_library(ion_warnings INTERFACE)
target_compile_options(ion_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                       -Wno-sign-conversion)

# ---- engine library: everything except the UI ------------------------------
add_library(ion_engine STATIC
  src/studio/harmony.cpp
  src/studio/voice_leading.cpp
  src/studio/chord_play.cpp
  src/studio/chord_parts.cpp
  src/studio/chart.cpp
  src/studio/chart_json.cpp
  src/studio/chord_parts_json.cpp
  src/studio/tones.cpp
  src/studio/polyphony.cpp
  src/studio/chord_symbol.cpp
  src/studio/chord_search.cpp
  src/studio/identify.cpp
  src/studio/controls.cpp
  src/studio/control_position.cpp
  src/studio/mix.cpp
  src/studio/sound_audition.cpp
  src/studio/sounds.cpp
  src/studio/kits.cpp
  src/studio/setup.cpp
  src/library/drum_sounds.cpp
  src/studio/factory_sounds.cpp
  src/studio/effect_preset.cpp
  src/studio/curves.cpp
  src/studio/print.cpp
  src/studio/freeze.cpp
  src/studio/next_chord.cpp
  src/studio/groove.cpp
  src/studio/groove_json.cpp
  src/studio/steps.cpp
  src/studio/steps_json.cpp
  src/studio/motion.cpp
  src/studio/automation.cpp
  src/studio/agent.cpp
  src/studio/query.cpp
  src/studio/overview.cpp
  src/studio/check.cpp
  src/studio/pattern_pool.cpp
  src/studio/schema.cpp
  src/studio/meter.cpp
  src/studio/spectrum.cpp
  src/studio/groups.cpp
  src/studio/loudness_range.cpp
  src/studio/monitor.cpp
  src/studio/comparison.cpp
  src/studio/reference.cpp
  src/studio/mix_reference.cpp
  src/studio/bounce.cpp
  src/studio/listen.cpp
  src/studio/strip.cpp
  src/studio/song.cpp
  src/studio/arrange.cpp
  src/studio/cue.cpp
  src/studio/pads.cpp
  src/studio/pad_layout.cpp
  src/studio/chord_take.cpp
  src/studio/chord_read.cpp
  src/studio/note_grid.cpp
  src/studio/chord_read_json.cpp
  src/studio/overdub.cpp
  src/studio/timeline.cpp
  src/studio/clip_edit.cpp
  src/studio/comp.cpp
  src/project/pass_files.cpp
  src/studio/comp_edit.cpp
  src/studio/clip_playback.cpp
  src/studio/clip_clock.cpp
  src/studio/stretch.cpp
  src/studio/sequencer.cpp
  src/studio/beat_guide.cpp
  src/engine/midi_output.cpp
  src/studio/sync.cpp
  src/studio/song_json.cpp
  src/core/params.cpp
  src/core/version.cpp
  src/dsp/biquad.cpp
  src/library/fm_library.cpp
  src/library/fm_sound.cpp
  src/library/multisample.cpp
  src/library/recording.cpp
  src/library/sample_loader.cpp
  src/library/sample_index.cpp
  src/library/sample_phrases.cpp
  src/library/sample_sound.cpp
  src/library/sample_search.cpp
  src/library/slicer.cpp
  src/library/syx.cpp
  src/engine/channel_eq.cpp
  src/engine/clock.cpp
  src/engine/engine_types.cpp
  src/engine/fm/dx7_voice.cpp
  src/engine/drum/drum_engine.cpp
  src/engine/fm/fm_engine.cpp
  src/engine/fx/effects.cpp
  src/engine/fx/dynamics.cpp
  src/studio/insert_monitor.cpp
  src/engine/sampler/sampler_engine.cpp
  src/engine/acid/acid_engine.cpp
  src/engine/chip/chip_engine.cpp
  src/engine/plaits/plaits_engine.cpp
  src/engine/plaits/plaits_voice.cpp
  src/engine/crew.cpp
  src/engine/module.cpp
  src/engine/modulation.cpp
  src/audio/pipewire_out.cpp
  src/audio/wav.cpp
  src/audio/wave_writer.cpp
  src/audio/stream_take.cpp
  src/core/staged_file.cpp
  src/midi/alsa_seq_in.cpp
  src/midi/alsa_seq_out.cpp
  src/midi/midi_delivery.cpp
  src/midi/smf.cpp
  src/studio/midi_in.cpp
  src/studio/midi_out.cpp
  src/project/config.cpp
  src/project/offline.cpp
  src/project/paths.cpp
  src/project/history.cpp
  src/project/document.cpp
  src/project/changes.cpp
  src/project/proposal.cpp
  src/project/session.cpp
  src/project/media.cpp
  src/project/live.cpp
  src/project/track_layout.cpp
  src/project/session_song.cpp
  src/project/session_rec.cpp
  src/project/session_undo.cpp
  src/project/session_freeze.cpp
)
add_dependencies(ion_engine ion_version_header)
target_include_directories(ion_engine PUBLIC src ${ION_GENERATED_DIR})
target_link_libraries(ion_engine
  PUBLIC Threads::Threads nlohmann_json
  PRIVATE ion_warnings synth_dexed plaits open303 sqlite3 samplerate tomlplusplus dr_libs PkgConfig::PIPEWIRE PkgConfig::ALSA ${CMAKE_DL_LIBS})
target_precompile_headers(ion_engine PRIVATE <algorithm> <array> <functional> <map> <memory> <optional> <string> <vector> <filesystem> <nlohmann/json.hpp>)

# ---- executables -----------------------------------------------------------
add_library(ion_ui STATIC
  src/ui/acid_screen.cpp
  src/ui/algorithm_diagram.cpp
  src/ui/app.cpp
  src/ui/studio.cpp
  src/ui/guide.cpp
  src/ui/proposal_panel.cpp
  src/ui/history_panel.cpp
  src/ui/check_panel.cpp
  src/ui/cue_panel.cpp
  src/ui/pattern_panel.cpp
  src/ui/review_player.cpp
  src/ui/tracker_screen.cpp
  src/ui/tracker_inspector.cpp
  src/ui/step_grid.cpp
  src/ui/step_text_panel.cpp
  src/ui/edit_line.cpp
  src/ui/arrange_screen.cpp
  src/ui/scene_panel.cpp
  src/ui/song_view.cpp
  src/ui/chords_screen.cpp
  src/ui/chord_builder.cpp
  src/ui/chord_play_panel.cpp
  src/ui/parts_panel.cpp
  src/ui/chart_panel.cpp
  src/ui/voice_panel.cpp
  src/ui/chord_finder.cpp
  src/ui/chord_take_panel.cpp
  src/ui/chord_pad_panel.cpp
  src/ui/chord_read_panel.cpp
  src/ui/pass_panel.cpp
  src/ui/punch_panel.cpp
  src/ui/pitch_view.cpp
  src/ui/control_picker.cpp
  src/ui/curve_graph.cpp
  src/ui/next_panel.cpp
  src/ui/groove_panel.cpp
  src/ui/print_panel.cpp
  src/ui/kit_panel.cpp
  src/ui/setup_panel.cpp
  src/ui/motion_panel.cpp
  src/ui/curve_tools.cpp
  src/ui/automation_screen.cpp
  src/ui/clips_screen.cpp
  src/ui/clip_waveform.cpp
  src/ui/stretch_panel.cpp
  src/ui/master_screen.cpp
  src/ui/reference_panel.cpp
  src/ui/timing_panel.cpp
  src/ui/spectrum_panel.cpp
  src/ui/routing_panel.cpp
  src/ui/mix_panel.cpp
  src/ui/effect_panel.cpp
  src/ui/sound_panel.cpp
  src/ui/export_screen.cpp
  src/ui/profile_panel.cpp
  src/ui/chip_screen.cpp
  src/ui/drum_screen.cpp
  src/ui/envelope_view.cpp
  src/ui/fm_browse.cpp
  src/ui/freezer.cpp
  src/ui/fx_screen.cpp
  src/ui/instrument_screen.cpp
  src/ui/library_screen.cpp
  src/ui/mixer_screen.cpp
  src/ui/mod_screen.cpp
  src/ui/piano.cpp
  src/ui/key_state.cpp
  src/ui/plaits_screen.cpp
  src/ui/rec_screen.cpp
  src/ui/sample_browse.cpp
  src/ui/sample_panel.cpp
  src/ui/repair_panel.cpp
  src/ui/midi_panel.cpp
  src/ui/sample_view.cpp
  src/ui/sampler_screen.cpp
  src/ui/settings_screen.cpp
  src/ui/theme.cpp
  src/ui/tracks_screen.cpp
)
target_link_libraries(ion_ui PUBLIC ion_engine ftxui::component ftxui::dom ftxui::screen PRIVATE ion_warnings)
target_precompile_headers(ion_ui PRIVATE <algorithm> <array> <functional> <map> <memory> <optional> <string> <vector> <filesystem>
  <ftxui/component/component.hpp> <ftxui/component/event.hpp> <ftxui/dom/elements.hpp> <ftxui/screen/screen.hpp>)

add_executable(ion src/app/main.cpp)
target_link_libraries(ion PRIVATE ion_ui ion_warnings)

add_executable(ion-bench src/app/bench.cpp)
target_link_libraries(ion-bench PRIVATE ion_ui ion_engine ion_warnings)

add_executable(ion-song src/app/song_main.cpp src/app/brief.cpp src/app/find_chords.cpp src/app/read_project.cpp src/app/version_commands.cpp
  src/app/print_command.cpp src/app/listen_command.cpp src/app/sample_commands.cpp src/app/sound_commands.cpp)
target_link_libraries(ion-song PRIVATE ion_engine ion_warnings)
add_dependencies(ion ion-song)

add_executable(ion-render src/app/render.cpp)
target_link_libraries(ion-render PRIVATE ion_engine ion_warnings)

if(ION_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# Keep the executables together: export and the agent tools run ion-song.
set(CMAKE_INSTALL_DOCDIR "share/doc/ion" CACHE PATH "ion documentation")
include(GNUInstallDirs)
install(PROGRAMS "$<TARGET_FILE:ion>" DESTINATION "${CMAKE_INSTALL_BINDIR}" RENAME ion)
install(TARGETS ion-song RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(PROGRAMS agent/ion_mcp.py DESTINATION "${CMAKE_INSTALL_BINDIR}" RENAME ion-mcp)
install(FILES LICENSE CHANGELOG.md README.md AGENTS.md DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(DIRECTORY docs/ DESTINATION "${CMAKE_INSTALL_DOCDIR}/docs" FILES_MATCHING PATTERN "*.md" PATTERN "*.svg")
install(FILES examples/song.json examples/first-loop.json examples/offer_sections.py DESTINATION "${CMAKE_INSTALL_DOCDIR}/examples")
