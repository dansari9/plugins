cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal macOS binary")
endif()

# Bump on every build that is handed out: Logic caches Audio Units by version.
project(Pitch VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
FetchContent_Declare(
    JUCE
    URL https://github.com/juce-framework/JUCE/archive/refs/tags/8.0.15.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(JUCE)

set(PITCH_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND PITCH_FORMATS AU)
endif()

# Shared C++17 DSP core (copied verbatim from /workspace/pitch-build/core).
# Isolated in its own static library so a future PitchEngine drops in by replacing
# Source/core/engine/ and updating Source/core/PitchCore.cpp only.
add_library(PitchCoreLib STATIC
    Source/core/PitchCore.cpp
    Source/core/engine/PitchEngine.cpp
)
target_include_directories(PitchCoreLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Source/core)
set_target_properties(PitchCoreLib PROPERTIES POSITION_INDEPENDENT_CODE TRUE)
if(NOT MSVC)
    target_compile_options(PitchCoreLib PRIVATE -Wall -Wextra -Wno-unused-variable)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(PitchCoreLib PRIVATE -Wno-unused-private-field)
    endif()
endif()

# FROZEN IDENTIFIERS - never change them, or hosts lose the plug-in and saved sessions:
# AU aufx / PLUGIN_CODE Ptch / PLUGIN_MANUFACTURER_CODE Dwks / BUNDLE_ID com.dripworks.pitch.
# PLUGIN_NAME ("Pitch", what hosts show) and PRODUCT_NAME ("pitch", the bundle file names, following the family
# convention of starling/rust/crumb/arsonist/gulp) and COMPANY_NAME (Logic menu group, VST3 vendor) are display-only;
# the codes above may not change.
juce_add_plugin(Pitch
    COMPANY_NAME "daveydidit"
    COMPANY_COPYRIGHT "daveydidit"
    BUNDLE_ID com.dripworks.pitch
    PLUGIN_MANUFACTURER_CODE Dwks
    PLUGIN_CODE Ptch
    PLUGIN_NAME "Pitch"
    PRODUCT_NAME "pitch"
    DESCRIPTION "Pitch shifter"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    FORMATS ${PITCH_FORMATS}
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES Fx "Pitch Shift"
)

target_sources(Pitch PRIVATE Source/Pitch.cpp Source/PitchEditor.cpp)

# Geist Mono (SIL OFL 1.1, Assets/Fonts/OFL.txt) and Inter Medium (SIL OFL 1.1, Assets/Fonts/Inter-OFL.txt).
juce_add_binary_data(PitchFonts SOURCES
    Assets/Fonts/GeistMono-Regular.ttf Assets/Fonts/GeistMono-Medium.ttf Assets/Fonts/GeistMono-SemiBold.ttf
    Assets/Fonts/Inter-Medium.ttf)
set_target_properties(PitchFonts PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_compile_definitions(Pitch
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_FORCE_USE_LEGACY_PARAM_IDS=0
        JUCE_REPORT_APP_USAGE=0
)

target_link_libraries(Pitch
    PRIVATE
        PitchCoreLib
        PitchFonts
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# One test executable that drives the real processor and editor without a host.
add_executable(PitchTests Tests/PitchTests.cpp)
target_include_directories(PitchTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
target_link_libraries(PitchTests
    PRIVATE
        PitchCoreLib
        PitchFonts
        juce::juce_cryptography
        Pitch
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
# The tests compare floats deliberately and replace the global operator new for allocation checks.
if(NOT MSVC)
    set_source_files_properties(Tests/PitchTests.cpp PROPERTIES COMPILE_OPTIONS "-Wno-float-equal;-Wno-mismatched-new-delete")
endif()
set_target_properties(PitchTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_definitions(PitchTests PRIVATE
    JUCE_MODAL_LOOPS_PERMITTED=1
    PITCH_SPEC_JSON="${CMAKE_CURRENT_SOURCE_DIR}/Source/core/spec.json")
