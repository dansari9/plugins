cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal macOS binary")
endif()

# Bump on every build that is handed out: Logic caches Audio Units by version.
project(Liven VERSION 0.4.0 LANGUAGES C CXX)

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

set(LIVEN_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND LIVEN_FORMATS AU)
endif()

# FROZEN IDENTIFIERS - never change them, or hosts lose the plug-in and saved sessions:
# AU aufx / PLUGIN_CODE Vbrt / PLUGIN_MANUFACTURER_CODE Dwks / BUNDLE_ID com.dripworks.vibrate.
# PLUGIN_NAME / PRODUCT_NAME ("Liven", also the bundle file names) and COMPANY_NAME (Logic menu group, VST3 vendor) are
# display-only and may change before release; the codes above may not.
juce_add_plugin(Liven
    COMPANY_NAME "daveydidit"
    COMPANY_COPYRIGHT "daveydidit"
    BUNDLE_ID com.dripworks.vibrate
    PLUGIN_MANUFACTURER_CODE Dwks
    PLUGIN_CODE Vbrt
    PLUGIN_NAME "Liven"
    PRODUCT_NAME "Liven"
    DESCRIPTION "Stereo widener that drifts pitch, pan and delay."
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    FORMATS ${LIVEN_FORMATS}
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES Fx Modulation
)

target_sources(Liven PRIVATE Source/Liven.cpp Source/LivenEditor.cpp Source/State.cpp)

# Geist Mono (SIL OFL 1.1, Assets/Fonts/OFL.txt), the same faces as Rootnote. Inter Medium (SIL OFL 1.1,
# Assets/Fonts/Inter-OFL.txt) sets the title: a static instance (wght 500, opsz 14.4, ASCII) of Inter-Variable.ttf,
# the site's file, as JUCE does not set a variable font's axes.
juce_add_binary_data(LivenFonts SOURCES
    Assets/Fonts/Inter-Medium.ttf Assets/Fonts/Inter-OFL.txt
    Assets/Fonts/GeistMono-Regular.ttf Assets/Fonts/GeistMono-Medium.ttf Assets/Fonts/GeistMono-SemiBold.ttf
    Assets/Riso/liven-ink.png Assets/Riso/liven-paper.png)
set_target_properties(LivenFonts PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_compile_definitions(Liven
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_FORCE_USE_LEGACY_PARAM_IDS=0
        JUCE_REPORT_APP_USAGE=0
)

target_link_libraries(Liven
    PRIVATE
        LivenFonts
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# One test executable that drives the real processor and editor without a host.
add_executable(LivenTests Tests/LivenTests.cpp)
target_include_directories(LivenTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
target_link_libraries(LivenTests
    PRIVATE
        LivenFonts
        juce::juce_cryptography
        Liven
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
# The tests compare floats bit-exactly on purpose and replace the global operator new.
if(NOT MSVC)
    set_source_files_properties(Tests/LivenTests.cpp PROPERTIES COMPILE_OPTIONS "-Wno-float-equal;-Wno-mismatched-new-delete")
endif()
set_target_properties(LivenTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_definitions(LivenTests PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1) # public message pump for the editor tests

if(MSVC)
    target_compile_options(Liven PRIVATE /fp:strict)
    target_compile_options(LivenTests PRIVATE /fp:strict)
else()
    target_compile_options(Liven PRIVATE -ffp-contract=off)
    target_compile_options(LivenTests PRIVATE -ffp-contract=off)
endif()
