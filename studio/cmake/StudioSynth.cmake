# Ion Studio uses the same pinned GPL-3.0 Synth_Dexed as the original synth.
# Build a corrected translation unit in the binary tree, leaving the original
# checkout and other consumers unchanged. The small substitutions remain
# visible here for review when updating that dependency.
function(ion_studio_dexed)
  get_target_property(sources synth_dexed SOURCES)
  set(input "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/synth_dexed/src/dexed.cpp")
  cmake_path(NORMAL_PATH input)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input}")
  file(READ "${input}" source)
  # Lfo::reset reads the patch before loadInitVoice in the constructor.
  # Give it the actual init patch. Start its phase and delay at zero.
  string(REPLACE "  lastKeyDown = -1;\n  lfo.reset(data + 137);"
                 "  lastKeyDown = -1;\n  lfo.reset(init_voice + 137);" source "${source}")
  string(REPLACE "   max_notes{maxnotes}," "   data{}, max_notes{maxnotes}, controllers{}, lfo{},"
                 source "${source}")
  # Dexed::keyup compares every voice's midi_note, including never-used ones.
  string(REPLACE "new ProcessorVoice[max_notes];" "new ProcessorVoice[max_notes]{};" source "${source}")
  # The check guards against silent loss of fixes on a dependency update.
  if(NOT source MATCHES "lfo.reset\\(init_voice" OR NOT source MATCHES "controllers\\{\\}, lfo\\{\\}" OR
     NOT source MATCHES "new ProcessorVoice\\[max_notes\\]\\{\\}")
    message(FATAL_ERROR "Review the Studio Synth_Dexed initialization fixes against this version")
  endif()
  set(output "${CMAKE_CURRENT_BINARY_DIR}/generated/dexed.cpp")
  file(GENERATE OUTPUT "${output}" CONTENT "${source}")
  list(REMOVE_ITEM sources "${input}")
  list(APPEND sources "${output}")
  set_property(TARGET synth_dexed PROPERTY SOURCES "${sources}")
endfunction()
ion_studio_dexed()
