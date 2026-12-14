# SPDX-License-Identifier: AGPL-3.0-or-later
# Test helpers for a product's own test programs that use JUCE (since 0.16.0, only with
# CHEEBOW_KIT_WITH_PLUGIN_BUILD=ON).
# CheebowAudioKit::testing_juce — helpers for tests of a juce::AudioProcessor (headers only):
# cheebow/testing/ParameterDump.h.
add_library(cheebow_testing_juce INTERFACE)
add_library(CheebowAudioKit::testing_juce ALIAS cheebow_testing_juce)
target_include_directories(cheebow_testing_juce INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cheebow_testing_juce INTERFACE cheebow_testing_core juce::juce_audio_processors)

# CheebowAudioKit::testing_juce_main — a main() that runs every JUCE UnitTest.
add_library(cheebow_testing_juce_main INTERFACE)
add_library(CheebowAudioKit::testing_juce_main ALIAS cheebow_testing_juce_main)
target_sources(cheebow_testing_juce_main INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src/JuceUnitTestMain.cpp")
target_link_libraries(cheebow_testing_juce_main INTERFACE cheebow_testing_juce juce::juce_gui_basics)
