add_executable(ion-tests
  test_main.cpp
  test_studio.cpp
  test_midi_file.cpp
  test_chords.cpp
  test_chord_search.cpp
  test_chord_take.cpp
  test_chord_read.cpp
  test_chord_play.cpp
  test_chord_parts.cpp
  test_chart.cpp
  test_cues.cpp
  test_grid.cpp
  test_clips.cpp
  test_punch.cpp
  test_overview.cpp
  test_comp.cpp
  test_check.cpp
  test_pattern_pool.cpp
  test_scenes.cpp
  test_chase.cpp
  test_expression.cpp
  test_clip_clock.cpp
  test_arrange.cpp
  test_automation.cpp
  test_curves.cpp
  test_next_chord.cpp
  test_groove.cpp
  test_steps.cpp
  test_kits.cpp
  test_setups.cpp
  test_motion.cpp
  test_sounds.cpp
  test_overdub.cpp
  test_master.cpp
  test_spectrum.cpp
  test_groups.cpp
  test_mix.cpp
  test_sample_index.cpp
  test_media.cpp
  test_proposal.cpp
  test_history.cpp
  test_reference.cpp
  test_mix_reference.cpp
  test_beat_guide.cpp
  test_voice_leading.cpp
  test_loudness.cpp
  test_spsc.cpp
  test_syx.cpp
  test_dx7.cpp
  test_envelope.cpp
  test_drum.cpp
  test_library.cpp
  test_fm.cpp
  test_fm_handover.cpp
  test_fx.cpp
  test_dynamics.cpp
  test_midi_alsa.cpp
  test_midi_output.cpp
  test_module.cpp
  test_params_eq.cpp
  test_sampler.cpp
  test_session.cpp
  test_recording.cpp
  test_undo.cpp
  test_plaits.cpp
  test_modulation.cpp test_multisample.cpp
  test_acid.cpp
  test_chip.cpp
  test_sweep.cpp
  test_rt.cpp
  test_app.cpp
  test_render.cpp
  test_ui.cpp
  test_version.cpp
  test_playback_faults.cpp
  test_project_faults.cpp
  test_freeze.cpp
  test_tracks.cpp
  test_loops.cpp
)
target_link_libraries(ion-tests PRIVATE ion_ui ion_engine plaits dr_libs samplerate ion_warnings doctest PkgConfig::ALSA ${CMAKE_DL_LIBS})
target_include_directories(ion-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(ion-tests PRIVATE ION_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
add_test(NAME ion-tests COMMAND ion-tests)
add_dependencies(ion-tests ion-song)

# Dev tool: pretends to be an OXI One on the ALSA sequencer (see TESTING notes).
add_executable(fake-oxi tools/fake_oxi.cpp)
target_link_libraries(fake-oxi PRIVATE PkgConfig::ALSA)

# Release tool: builds the demo project from a DX7 bank on this machine.

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME studio-exchange COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/agent_test.py $<TARGET_FILE:ion-song>)
  add_test(NAME studio-terminal COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/terminal_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-keyboard COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/keyboard_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-listen COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/listen_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-songs COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/songs_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-tour COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/walkthrough_test.py)
  add_test(NAME studio-freeze COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/freeze_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-profile COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/profile_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-mastering COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/mastering_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-groups COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/groups_test.py $<TARGET_FILE:ion-song>)
  add_test(NAME studio-takes COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/takes_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-history COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/history_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-pool COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/pool_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-read-chords COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/read_chords_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-scenes COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/scenes_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-inspector COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/inspector_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-brief COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/brief_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-chart COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/chart_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-chord-parts COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/parts_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-chord-play COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/chord_play_test.py $<TARGET_FILE_DIR:ion>)
  set_tests_properties(studio-chord-play studio-chord-parts studio-chart studio-inspector studio-scenes studio-brief PROPERTIES TIMEOUT 90)
  add_test(NAME studio-cues COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/cues_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-song-clips COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/song_clips_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-punch COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/punch_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-overview COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/overview_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-timing COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/timing_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-reference COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/reference_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-pads COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/pads_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-voices COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/voice_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-motion COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/motion_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-sounds COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/sounds_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-instruments COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/instruments_test.py $<TARGET_FILE_DIR:ion>)
  set_tests_properties(studio-instruments PROPERTIES TIMEOUT 90)
  add_test(NAME studio-groove COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/groove_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-setups COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/setups_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-kits COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/kits_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-steps COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/steps_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-print COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/print_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-next COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/next_chord_test.py $<TARGET_FILE_DIR:ion>)
  set_tests_properties(studio-voices studio-motion studio-sounds studio-groove studio-next studio-print studio-steps studio-kits studio-setups PROPERTIES TIMEOUT 90)
  set_tests_properties(studio-cues studio-song-clips studio-punch studio-overview studio-pads studio-reference studio-timing PROPERTIES TIMEOUT 90)
  add_test(NAME studio-grid COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/grid_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-dynamics COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/dynamics_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-samples COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/samples_test.py $<TARGET_FILE_DIR:ion>)
  add_test(NAME studio-midi-out COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/midi_output_test.py $<TARGET_FILE_DIR:ion>)
  set_tests_properties(studio-midi-out PROPERTIES TIMEOUT 90)
  add_test(NAME studio-proposals COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/proposals_test.py $<TARGET_FILE_DIR:ion>)
  set_tests_properties(studio-terminal studio-profile studio-mastering studio-groups studio-takes studio-history studio-pool studio-read-chords studio-grid studio-dynamics studio-samples studio-proposals PROPERTIES TIMEOUT 90)
  if(Python3_VERSION VERSION_GREATER_EQUAL 3.9)
    add_test(NAME studio-mcp COMMAND ${CMAKE_COMMAND} -E env "ION_SONG=$<TARGET_FILE:ion-song>"
      ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/mcp_test.py
      ${Python3_EXECUTABLE} -I -B ${CMAKE_SOURCE_DIR}/agent/ion_mcp.py)
    set_tests_properties(studio-mcp PROPERTIES TIMEOUT 180)
  endif()
endif()

# These drive the program and ion-song through the saved files. live_test.py
# covers a project that's open while ion-song edits it.
get_property(all_tests DIRECTORY PROPERTY TESTS)
foreach(name IN LISTS all_tests)
  if(name MATCHES "^studio-")
    set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT "ION_LIVE=0;ION_SONG_FULL=1")
  endif()
endforeach()
if(Python3_Interpreter_FOUND)
  add_test(NAME live COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/live_test.py $<TARGET_FILE_DIR:ion>)
  set_tests_properties(live PROPERTIES TIMEOUT 120)
endif()

add_executable(studio-soak tools/studio_soak.cpp)
target_link_libraries(studio-soak PRIVATE ion_engine ion_warnings)

# Plaits was designed for zero-initialized static storage. Poison new glibc
# allocations to reproduce the filter instability seen with recycled memory.
add_test(NAME studio-dsp-init COMMAND ion-tests "--test-case=sweep: every engine*,plaits:*")
set_tests_properties(studio-dsp-init PROPERTIES ENVIRONMENT "MALLOC_PERTURB_=128" TIMEOUT 120)

add_executable(studio-clock-soak tools/clock_soak.cpp)
target_link_libraries(studio-clock-soak PRIVATE ion_engine ion_warnings)

foreach(boundary signed unsigned)
  add_test(NAME studio-transport-${boundary} COMMAND studio-soak 12 4 ${boundary})
  add_test(NAME studio-clock-${boundary} COMMAND studio-clock-soak 12 4 ${boundary})
  set_tests_properties(studio-transport-${boundary} studio-clock-${boundary} PROPERTIES TIMEOUT 120)
endforeach()

add_executable(studio-output-soak tools/output_soak.cpp)
target_link_libraries(studio-output-soak PRIVATE ion_engine ion_warnings)
