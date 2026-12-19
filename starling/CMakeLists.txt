cmake_minimum_required(VERSION 3.22)

if(WIN32)
    message(FATAL_ERROR "Starling targets macOS and Linux")
endif()

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal macOS binary")
endif()

# Bump on every build that is handed out: Logic caches Audio Units by version.
project(Starling VERSION 0.6.0 LANGUAGES C CXX)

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

set(STARLING_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND STARLING_FORMATS AU)
endif()

# FROZEN IDENTIFIERS - never change them, or hosts lose the plug-in and saved sessions:
# AU aumf (MIDI-controlled effect, so Logic can route a MIDI track into it) / PLUGIN_CODE Silt /
# PLUGIN_MANUFACTURER_CODE Dwks / BUNDLE_ID com.dripworks.silt / COMPANY_NAME daveydidit.
# The plug-in was called silt until 0.4.3; the codes and the bundle id keep that name on purpose. PLUGIN_NAME
# ("Starling", what hosts show) and PRODUCT_NAME ("starling", the bundle file names) are display-only.
juce_add_plugin(Starling
    COMPANY_NAME "daveydidit"
    COMPANY_COPYRIGHT "daveydidit"
    BUNDLE_ID com.dripworks.silt
    PLUGIN_MANUFACTURER_CODE Dwks
    PLUGIN_CODE Silt
    PLUGIN_NAME "Starling"
    PRODUCT_NAME "starling"
    DESCRIPTION "Granular effect"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    FORMATS ${STARLING_FORMATS}
    AU_MAIN_TYPE kAudioUnitType_MusicEffect
    VST3_CATEGORIES Fx
)

target_sources(Starling PRIVATE Source/Starling.cpp Source/StarlingEditor.cpp)

# Geist Mono (SIL OFL 1.1, Assets/Fonts/OFL.txt), the same faces as gulp. Inter Medium (SIL OFL 1.1,
# Assets/Fonts/Inter-OFL.txt) sets the title, matching Liven.
juce_add_binary_data(StarlingFonts SOURCES
    Assets/Fonts/Inter-Medium.ttf Assets/Fonts/Inter-OFL.txt
    Assets/Fonts/GeistMono-Regular.ttf Assets/Fonts/GeistMono-SemiBold.ttf)
set_target_properties(StarlingFonts PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_compile_definitions(Starling
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_FORCE_USE_LEGACY_PARAM_IDS=0
)

# Every block size must render bit-identically (StarlingTests' dense block equivalence). With FMA targets (e.g. GCC 15
# -march=x86-64-v3 reproduces the ubuntu-26.04 runner exactly) the default -ffp-contract=fast fuses the scalar and
# batched grain readers differently (2.98e-08 mismatches).
target_compile_options(Starling PRIVATE -ffp-contract=off)

target_link_libraries(Starling
    PRIVATE
        StarlingFonts
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# One test executable that drives the real processor and editor without a host.
add_executable(StarlingTests Tests/StarlingTests.cpp)
target_include_directories(StarlingTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
target_link_libraries(StarlingTests
    PRIVATE
        StarlingFonts
        juce::juce_cryptography
        Starling
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
# The tests compare floats bit-exactly on purpose and replace the global operator new.
set_source_files_properties(Tests/StarlingTests.cpp PROPERTIES COMPILE_OPTIONS "-Wno-float-equal;-Wno-mismatched-new-delete")
set_target_properties(StarlingTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_definitions(StarlingTests PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1) # public message pump for the editor tests

target_compile_definitions(StarlingTests PRIVATE STARLING_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Tests" STARLING_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
