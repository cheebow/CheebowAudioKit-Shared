# SPDX-License-Identifier: AGPL-3.0-or-later
# Test helpers for a product's own test programs (since 0.16.0, only with CHEEBOW_KIT_WITH_PLUGIN_BUILD=ON).
# CheebowAudioKit::testing_core — JUCE-independent helpers (headers only): cheebow/testing/SignalAnalysis.h,
# AllocationWatch.h, FileFaults.h.
add_library(cheebow_testing_core INTERFACE)
add_library(CheebowAudioKit::testing_core ALIAS cheebow_testing_core)
target_include_directories(cheebow_testing_core INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(cheebow_testing_core INTERFACE cxx_std_20)

# CheebowAudioKit::testing_alloc — counts allocations by replacing operator new / delete. The replacement acts on the
# whole program: only a test executable links it, never a plug-in. Its source is handed to the consumer as it is
# (in a static library the replacement may not be linked).
add_library(cheebow_testing_alloc INTERFACE)
add_library(CheebowAudioKit::testing_alloc ALIAS cheebow_testing_alloc)
target_sources(cheebow_testing_alloc INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src/AllocationWatch.cpp")
target_link_libraries(cheebow_testing_alloc INTERFACE cheebow_testing_core)
